/*
 * CanvasBio CB2100 SPI fingerprint sensor driver for libfprint
 *
 * Found in the Samsung Galaxy Book S (Lakefield), ACPI HID "CB2100".
 * Protocol worked out from the Windows driver (CanvasBioFingerprintDriver.dll
 * 3.2.32.882) and the CB2000 USB protocol notes; the CB2000 is the same sensor
 * family behind a USB bridge.
 *
 * Copyright (C) 2025 Jhordan Pastorello
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#define FP_COMPONENT "canvasbio_spi"

#include <config.h>
#include "drivers_api.h"

#ifndef HAVE_UDEV
#error "canvasbio_spi requires udev"
#endif

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <linux/gpio.h>
#include <linux/spi/spidev.h>

/*
 * Bus notes
 *  - SPI mode 3 with an active-high chip select. With the active-low chip
 *    select that ACPI describes the sensor never drives MISO.
 *  - Register read:  write "a8 reg", then read the value bytes.
 *  - Register write: "a9 reg v0 [v1]".
 *  - Image read:     write "a8 06 00", then read width * height bytes.
 *  - Reset and finger detect are GPIOs (ACPI GpioIo / GpioInt of the SFPS
 *    node). The finger detect line reads 1 while an armed sensor is touched.
 */

#define CB_SPI_MODE        (SPI_MODE_3 | SPI_CS_HIGH)
#define CB_SPI_SPEED_HZ    2000000

#define CB_GPIO_CHIP_LABEL "INT34C4:00"
#define CB_GPIO_RESET      80
#define CB_GPIO_IRQ        202

#define CB_CHIP_ID_CB2100  0x34
#define CB_IMG_WIDTH       112
#define CB_IMG_HEIGHT      96
#define CB_IMG_SIZE        (CB_IMG_WIDTH * CB_IMG_HEIGHT)

#define CB_REG_IMAGE       0x06
#define CB_REG_STATUS      0x20
#define CB_REG_CHIP_ID     0xb9

/* Exposure for captures; 0xa8 (the Windows detect value) saturates. */
#define CB_CAPTURE_EXPOSURE 0x08

#define CB_POLL_MS            20
#define CB_REARM_POLLS        25   /* re-arm detection every ~0.5 s */
#define CB_SETTLE_MS          150
#define CB_CAPTURE_TRIES      4
#define CB_DARK_LEVEL         12
#define CB_MAX_DARK_PERCENT   20
#define CB_FINGER_OFF_WAIT_MS 80

/* Register init for chip 0x34, from the Windows driver table. */
static const guint8 cb2100_init[][3] = {
  { 0x60, 0x1b, 0x00 }, { 0x50, 0x21, 0x00 }, { 0x61, 0x00, 0x00 },
  { 0x62, 0x00, 0x1a }, { 0x63, 0x00, 0x1a }, { 0x64, 0x04, 0x0a },
  { 0x66, 0x0f, 0x80 }, { 0x67, 0x1b, 0x00 }, { 0x68, 0x00, 0x0f },
  { 0x69, 0x00, 0x14 }, { 0x6a, 0x00, 0x19 }, { 0x6c, 0x00, 0x19 },
  { 0x40, 0x43, 0x00 }, { 0x41, 0x6f, 0x00 }, { 0x55, 0x20, 0x00 },
  { 0x5f, 0x00, 0x00 }, { 0x52, 0x27, 0x00 },
};

struct _FpiDeviceCanvasbioSpi
{
  FpImageDevice parent;

  int           spi_fd;
  int           reset_fd;
  int           irq_fd;

  FpiSsm       *ssm;
  gboolean      deactivating;
  guint         tries;
  guint         polls;
  gboolean      image_ok;
  guint8       *image;
};

G_DECLARE_FINAL_TYPE (FpiDeviceCanvasbioSpi, fpi_device_canvasbio_spi, FPI,
                      DEVICE_CANVASBIO_SPI, FpImageDevice);
G_DEFINE_TYPE (FpiDeviceCanvasbioSpi, fpi_device_canvasbio_spi, FP_TYPE_IMAGE_DEVICE);

static const FpIdEntry id_table[] = {
  { .udev_types = FPI_DEVICE_UDEV_SUBTYPE_SPIDEV, .spi_acpi_id = "CB2100" },
  { .udev_types = 0 }
};

/* ---------------------------------------------------------------- GPIO */

static int
gpio_open_chip (GError **error)
{
  g_autoptr(GDir) dir = g_dir_open ("/dev", 0, error);
  const gchar *name;

  if (!dir)
    return -1;

  while ((name = g_dir_read_name (dir)))
    {
      g_autofree gchar *path = NULL;
      struct gpiochip_info info = { 0 };
      int fd;

      if (!g_str_has_prefix (name, "gpiochip"))
        continue;

      path = g_build_filename ("/dev", name, NULL);
      fd = open (path, O_RDWR | O_CLOEXEC);
      if (fd < 0)
        continue;

      if (ioctl (fd, GPIO_GET_CHIPINFO_IOCTL, &info) == 0 &&
          g_strcmp0 (info.label, CB_GPIO_CHIP_LABEL) == 0)
        return fd;

      close (fd);
    }

  g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
               "GPIO controller %s not found", CB_GPIO_CHIP_LABEL);
  return -1;
}

static int
gpio_request_line (int chip_fd, guint offset, gboolean output, gboolean value, GError **error)
{
  struct gpio_v2_line_request req = { 0 };

  req.offsets[0] = offset;
  req.num_lines = 1;
  g_strlcpy (req.consumer, "canvasbio_spi", sizeof (req.consumer));

  if (output)
    {
      req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
      req.config.num_attrs = 1;
      req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
      req.config.attrs[0].attr.values = value ? 1 : 0;
      req.config.attrs[0].mask = 1;
    }
  else
    {
      req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
    }

  if (ioctl (chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Unable to request GPIO line %u: %s", offset, g_strerror (errno));
      return -1;
    }

  return req.fd;
}

static gboolean
gpio_set (int line_fd, gboolean value)
{
  struct gpio_v2_line_values v = { .bits = value ? 1 : 0, .mask = 1 };

  return ioctl (line_fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &v) == 0;
}

static gboolean
gpio_get (int line_fd)
{
  struct gpio_v2_line_values v = { .bits = 0, .mask = 1 };

  if (ioctl (line_fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &v) < 0)
    return FALSE;

  return (v.bits & 1) != 0;
}

/* ----------------------------------------------------------- Registers */

static gboolean
cb_write (FpiDeviceCanvasbioSpi *self, const guint8 *data, gsize len, GError **error)
{
  g_autoptr(FpiSpiTransfer) xfer = fpi_spi_transfer_new (FP_DEVICE (self), self->spi_fd);

  fpi_spi_transfer_write (xfer, len);
  memcpy (xfer->buffer_wr, data, len);
  return fpi_spi_transfer_submit_sync (xfer, error);
}

#define CB_W(self, err, ...) \
  G_STMT_START { \
    const guint8 _b[] = { 0xa9, __VA_ARGS__ }; \
    if (!cb_write ((self), _b, sizeof (_b), (err))) \
      return FALSE; \
  } G_STMT_END

static gboolean
cb_read (FpiDeviceCanvasbioSpi *self, guint8 reg, guint8 *out, gsize len, GError **error)
{
  g_autoptr(FpiSpiTransfer) xfer = fpi_spi_transfer_new (FP_DEVICE (self), self->spi_fd);

  fpi_spi_transfer_write (xfer, 2);
  xfer->buffer_wr[0] = 0xa8;
  xfer->buffer_wr[1] = reg;
  fpi_spi_transfer_read_full (xfer, out, len, NULL);
  return fpi_spi_transfer_submit_sync (xfer, error);
}

static gboolean
cb_configure_bus (FpiDeviceCanvasbioSpi *self, GError **error)
{
  guint8 mode = CB_SPI_MODE;
  guint8 bits = 8;
  guint32 speed = CB_SPI_SPEED_HZ;

  if (ioctl (self->spi_fd, SPI_IOC_WR_MODE, &mode) < 0 ||
      ioctl (self->spi_fd, SPI_IOC_WR_BITS_PER_WORD, &bits) < 0 ||
      ioctl (self->spi_fd, SPI_IOC_WR_MAX_SPEED_HZ, &speed) < 0)
    {
      g_set_error (error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Unable to configure SPI bus: %s", g_strerror (errno));
      return FALSE;
    }
  return TRUE;
}

static gboolean
cb_load_init (FpiDeviceCanvasbioSpi *self, GError **error)
{
  const guint8 wake[] = { 0x4f, 0x80 };
  guint8 id = 0;
  guint i;

  if (!cb_write (self, wake, sizeof (wake), error))
    return FALSE;
  CB_W (self, error, 0x4f, 0x80);

  if (!cb_read (self, CB_REG_CHIP_ID, &id, 1, error))
    return FALSE;

  if (id != CB_CHIP_ID_CB2100)
    {
      g_set_error (error, FP_DEVICE_ERROR, FP_DEVICE_ERROR_NOT_SUPPORTED,
                   "Unexpected chip id 0x%02x", id);
      return FALSE;
    }

  for (i = 0; i < G_N_ELEMENTS (cb2100_init); i++)
    CB_W (self, error, cb2100_init[i][0], cb2100_init[i][1], cb2100_init[i][2]);

  CB_W (self, error, 0x09, 0x00, 0x00);  /* clear interrupt */
  CB_W (self, error, 0x0c, 0x00);        /* power on */
  return TRUE;
}

/* Arm finger detection; the IRQ line goes high once a finger touches. */
static gboolean
cb_arm_part1 (FpiDeviceCanvasbioSpi *self, GError **error)
{
  CB_W (self, error, 0x5d, 0x4d, 0x00);
  CB_W (self, error, 0x51, 0xa8, 0x25);
  CB_W (self, error, 0x03, 0x00);
  CB_W (self, error, 0x38, 0x01, 0x00);
  CB_W (self, error, 0x10, 0x60, 0x00);
  CB_W (self, error, 0x3b, 0x14, 0x00);
  CB_W (self, error, 0x3d, 0xff, 0x0f);
  CB_W (self, error, 0x26, 0x30, 0x00);
  CB_W (self, error, 0x2f, 0xf6, 0xff);
  CB_W (self, error, 0x09, 0x00, 0x00);
  CB_W (self, error, 0x0c, 0x00);
  return TRUE;
}

static gboolean
cb_arm_part2 (FpiDeviceCanvasbioSpi *self, GError **error)
{
  guint8 st[2];

  if (!cb_read (self, CB_REG_STATUS, st, 2, error))
    return FALSE;
  fp_dbg ("armed, status %02x %02x", st[0], st[1]);
  return TRUE;
}

static gboolean
cb_arm_part3 (FpiDeviceCanvasbioSpi *self, GError **error)
{
  CB_W (self, error, 0x04, 0x00);
  return TRUE;
}

/* Acknowledge a detection and switch to image mode. */
static gboolean
cb_capture_part1 (FpiDeviceCanvasbioSpi *self, GError **error)
{
  guint8 b[2];

  if (!cb_read (self, 0x08, b, 1, error))
    return FALSE;
  CB_W (self, error, 0x09, 0x00, 0x00);
  if (!cb_read (self, 0x3e, b, 2, error))
    return FALSE;
  CB_W (self, error, 0x03, 0x00, 0x00);
  if (!cb_read (self, CB_REG_STATUS, b, 2, error))
    return FALSE;
  CB_W (self, error, 0x0d, 0x00);
  CB_W (self, error, 0x10, 0x00, 0x01);
  CB_W (self, error, 0x26, 0x00, 0x00);
  CB_W (self, error, 0x09, 0x00, 0x00);
  CB_W (self, error, 0x0c, 0x00);
  return TRUE;
}

static gboolean
cb_capture_part2 (FpiDeviceCanvasbioSpi *self, GError **error)
{
  guint8 st[2];

  if (!cb_read (self, CB_REG_STATUS, st, 2, error))
    return FALSE;
  CB_W (self, error, 0x5d, 0x4d, 0x00);
  CB_W (self, error, 0x51, CB_CAPTURE_EXPOSURE, 0x25);
  CB_W (self, error, 0x04, 0x00, 0x00);
  CB_W (self, error, 0x09, 0x00, 0x00);
  return TRUE;
}

static gboolean
cb_idle (FpiDeviceCanvasbioSpi *self, GError **error)
{
  guint8 b;

  if (!cb_read (self, 0x08, &b, 1, error))
    return FALSE;
  CB_W (self, error, 0x09, 0x00, 0x00);
  CB_W (self, error, 0x03, 0x00, 0x00);
  CB_W (self, error, 0x0d, 0x00);
  return TRUE;
}

/* ---------------------------------------------------------- Operations */

enum {
  ACT_RESET_LOW,
  ACT_RESET_HIGH,
  ACT_INIT,
  ACT_POWER_CHECK,
  ACT_NSTATES,
};

enum {
  ON_ARM,
  ON_ARM_STATUS,
  ON_ARM_DONE,
  ON_POLL,
  ON_NSTATES,
};

enum {
  CAP_SETTLE,
  CAP_MODE,
  CAP_EXPOSURE,
  CAP_READ,
  CAP_CHECK,
  CAP_NSTATES,
};

enum {
  OFF_ACK,
  OFF_ARM_STATUS,
  OFF_ARM_DONE,
  OFF_CHECK,
  OFF_NSTATES,
};

#define FAIL_IF(cond) \
  G_STMT_START { if (!(cond)) { fpi_ssm_mark_failed (ssm, error); return; } } G_STMT_END

static void
activate_ssm (FpiSsm *ssm, FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  GError *error = NULL;
  guint8 st[2];

  switch (fpi_ssm_get_cur_state (ssm))
    {
    case ACT_RESET_LOW:
      gpio_set (self->reset_fd, FALSE);
      fpi_ssm_next_state_delayed (ssm, 20);
      break;

    case ACT_RESET_HIGH:
      gpio_set (self->reset_fd, TRUE);
      self->polls = 0;
      fpi_ssm_next_state_delayed (ssm, 100);
      break;

    case ACT_INIT:
      FAIL_IF (cb_configure_bus (self, &error));
      FAIL_IF (cb_load_init (self, &error));
      fpi_ssm_next_state_delayed (ssm, 5);
      break;

    case ACT_POWER_CHECK:
      FAIL_IF (cb_read (self, CB_REG_STATUS, st, 2, &error));
      if (st[0] == 0x01 && st[1] == 0x02)
        {
          fpi_ssm_mark_completed (ssm);
        }
      else if (++self->polls < 10)
        {
          fpi_ssm_jump_to_state_delayed (ssm, ACT_POWER_CHECK, 10);
        }
      else
        {
          fpi_ssm_mark_failed (ssm, fpi_device_error_new_msg (FP_DEVICE_ERROR_GENERAL,
                                                              "Sensor did not power up (status %02x %02x)",
                                                              st[0], st[1]));
        }
      break;
    }
}

static void
finger_on_ssm (FpiSsm *ssm, FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  GError *error = NULL;

  if (self->deactivating)
    {
      fpi_ssm_mark_completed (ssm);
      return;
    }

  switch (fpi_ssm_get_cur_state (ssm))
    {
    case ON_ARM:
      FAIL_IF (cb_arm_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 20);
      break;

    case ON_ARM_STATUS:
      FAIL_IF (cb_arm_part2 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 14);
      break;

    case ON_ARM_DONE:
      FAIL_IF (cb_arm_part3 (self, &error));
      self->polls = 0;
      fpi_ssm_next_state (ssm);
      break;

    case ON_POLL:
      if (gpio_get (self->irq_fd))
        {
          fpi_ssm_mark_completed (ssm);
          return;
        }
      /* Re-arm now and then, as the tested capture loop did. */
      if (++self->polls >= CB_REARM_POLLS)
        fpi_ssm_jump_to_state (ssm, ON_ARM);
      else
        fpi_ssm_jump_to_state_delayed (ssm, ON_POLL, CB_POLL_MS);
      break;
    }
}

static guint
dark_percent (const guint8 *img)
{
  guint dark = 0;
  guint i;

  for (i = 0; i < CB_IMG_SIZE; i++)
    if (img[i] < CB_DARK_LEVEL)
      dark++;

  return dark * 100 / CB_IMG_SIZE;
}

/* The sensor leaves short horizontal streaks (single-row runs of wrong
 * pixels, independent of the SPI clock). A vertical 3-tap median removes
 * them while keeping ridges, which are several rows wide. */
static void
median_vertical (const guint8 *in, guint8 *out)
{
  guint x, y;

  memcpy (out, in, CB_IMG_WIDTH);
  memcpy (out + (CB_IMG_HEIGHT - 1) * CB_IMG_WIDTH,
          in + (CB_IMG_HEIGHT - 1) * CB_IMG_WIDTH, CB_IMG_WIDTH);

  for (y = 1; y < CB_IMG_HEIGHT - 1; y++)
    for (x = 0; x < CB_IMG_WIDTH; x++)
      {
        guint8 a = in[(y - 1) * CB_IMG_WIDTH + x];
        guint8 b = in[y * CB_IMG_WIDTH + x];
        guint8 c = in[(y + 1) * CB_IMG_WIDTH + x];

        out[y * CB_IMG_WIDTH + x] = MAX (MIN (a, b), MIN (MAX (a, b), c));
      }
}

static void
image_read_cb (FpiSpiTransfer *transfer, FpDevice *dev, gpointer user_data, GError *error)
{
  if (error)
    fpi_ssm_mark_failed (transfer->ssm, error);
  else
    fpi_ssm_next_state (transfer->ssm);
}

static void
capture_ssm (FpiSsm *ssm, FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  GError *error = NULL;
  FpiSpiTransfer *xfer;
  guint dark;

  if (self->deactivating)
    {
      fpi_ssm_mark_completed (ssm);
      return;
    }

  switch (fpi_ssm_get_cur_state (ssm))
    {
    case CAP_SETTLE:
      self->image_ok = FALSE;
      /* The detection fires on first contact; give the finger time to settle. */
      fpi_ssm_next_state_delayed (ssm, CB_SETTLE_MS);
      break;

    case CAP_MODE:
      FAIL_IF (cb_capture_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 12);
      break;

    case CAP_EXPOSURE:
      FAIL_IF (cb_capture_part2 (self, &error));
      fpi_ssm_next_state (ssm);
      break;

    case CAP_READ:
      xfer = fpi_spi_transfer_new (dev, self->spi_fd);
      xfer->ssm = ssm;
      fpi_spi_transfer_write (xfer, 3);
      xfer->buffer_wr[0] = 0xa8;
      xfer->buffer_wr[1] = CB_REG_IMAGE;
      xfer->buffer_wr[2] = 0x00;
      fpi_spi_transfer_read_full (xfer, self->image, CB_IMG_SIZE, NULL);
      fpi_spi_transfer_submit (xfer, NULL, image_read_cb, NULL);
      break;

    case CAP_CHECK:
      dark = dark_percent (self->image);
      fp_dbg ("capture try %u: %u%% dark", self->tries, dark);

      if (dark > CB_MAX_DARK_PERCENT && ++self->tries < CB_CAPTURE_TRIES)
        {
          fpi_ssm_jump_to_state (ssm, CAP_SETTLE);
          return;
        }

      /* Reported from capture_done(), once this SSM is gone: the image
       * device core switches state (and calls us back) synchronously. */
      self->image_ok = dark <= CB_MAX_DARK_PERCENT;
      fpi_ssm_mark_completed (ssm);
      break;
    }
}

static void
finger_off_ssm (FpiSsm *ssm, FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  GError *error = NULL;

  if (self->deactivating)
    {
      fpi_ssm_mark_completed (ssm);
      return;
    }

  /* In image mode the IRQ line does not follow the finger, so re-arm the
   * detection and see whether it fires again. */
  switch (fpi_ssm_get_cur_state (ssm))
    {
    case OFF_ACK:
      FAIL_IF (cb_idle (self, &error));
      FAIL_IF (cb_arm_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 20);
      break;

    case OFF_ARM_STATUS:
      FAIL_IF (cb_arm_part2 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 14);
      break;

    case OFF_ARM_DONE:
      FAIL_IF (cb_arm_part3 (self, &error));
      fpi_ssm_next_state_delayed (ssm, CB_FINGER_OFF_WAIT_MS);
      break;

    case OFF_CHECK:
      if (gpio_get (self->irq_fd))
        fpi_ssm_jump_to_state_delayed (ssm, OFF_ACK, 50);
      else
        fpi_ssm_mark_completed (ssm);
      break;
    }
}

/* ------------------------------------------------------------- Driver */

static void
finish_deactivate (FpiDeviceCanvasbioSpi *self)
{
  g_autoptr(GError) error = NULL;

  self->deactivating = FALSE;
  if (!cb_idle (self, &error))
    fp_warn ("Failed to idle sensor: %s", error->message);
  fpi_image_device_deactivate_complete (FP_IMAGE_DEVICE (self), NULL);
}

static void
op_done (FpiDeviceCanvasbioSpi *self, FpiSsm *ssm, GError *error, gboolean *ok)
{
  *ok = FALSE;
  self->ssm = NULL;

  if (self->deactivating)
    {
      g_clear_error (&error);
      finish_deactivate (self);
      return;
    }

  if (error)
    {
      fpi_image_device_session_error (FP_IMAGE_DEVICE (self), error);
      return;
    }

  *ok = TRUE;
}

static void
finger_on_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  gboolean ok;

  op_done (self, ssm, error, &ok);
  if (ok)
    fpi_image_device_report_finger_status (FP_IMAGE_DEVICE (dev), TRUE);
}

static void
capture_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  gboolean ok;

  FpImage *img;

  op_done (self, ssm, error, &ok);
  if (!ok)
    return;

  if (!self->image_ok)
    {
      fpi_image_device_retry_scan (FP_IMAGE_DEVICE (dev), FP_DEVICE_RETRY_CENTER_FINGER);
      return;
    }

  img = fp_image_new (CB_IMG_WIDTH, CB_IMG_HEIGHT);
  img->ppmm = 20.0; /* ~50 um pixel pitch */
  img->flags = FPI_IMAGE_PARTIAL;
  median_vertical (self->image, img->data);
  fpi_image_device_image_captured (FP_IMAGE_DEVICE (dev), img);
}

static void
finger_off_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  gboolean ok;

  op_done (self, ssm, error, &ok);
  if (ok)
    fpi_image_device_report_finger_status (FP_IMAGE_DEVICE (dev), FALSE);
}

static void
start_op (FpiDeviceCanvasbioSpi *self, FpiSsmHandlerCallback handler, int nstates,
          FpiSsmCompletedCallback done, const char *name, gboolean quiet)
{
  g_assert (self->ssm == NULL);
  self->ssm = fpi_ssm_new_full (FP_DEVICE (self), handler, nstates, nstates, name);
  if (quiet)
    fpi_ssm_silence_debug (self->ssm);
  fpi_ssm_start (self->ssm, done);
}

static void
cb_change_state (FpImageDevice *dev, FpiImageDeviceState state)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  if (state == FPI_IMAGE_DEVICE_STATE_AWAIT_FINGER_ON)
    {
      start_op (self, finger_on_ssm, ON_NSTATES, finger_on_done, "finger-on", TRUE);
    }
  else if (state == FPI_IMAGE_DEVICE_STATE_CAPTURE)
    {
      self->tries = 0;
      start_op (self, capture_ssm, CAP_NSTATES, capture_done, "capture", FALSE);
    }
  else if (state == FPI_IMAGE_DEVICE_STATE_AWAIT_FINGER_OFF)
    {
      start_op (self, finger_off_ssm, OFF_NSTATES, finger_off_done, "finger-off", TRUE);
    }
}

static void
activate_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  self->ssm = NULL;
  fpi_image_device_activate_complete (FP_IMAGE_DEVICE (dev), error);
}

static void
cb_activate (FpImageDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  self->deactivating = FALSE;
  start_op (self, activate_ssm, ACT_NSTATES, activate_done, "activate", FALSE);
}

static void
cb_deactivate (FpImageDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  if (self->ssm)
    self->deactivating = TRUE;  /* the running operation finishes it */
  else
    finish_deactivate (self);
}

static void
close_fds (FpiDeviceCanvasbioSpi *self)
{
  if (self->irq_fd >= 0)
    close (self->irq_fd);
  if (self->reset_fd >= 0)
    close (self->reset_fd);
  if (self->spi_fd >= 0)
    close (self->spi_fd);
  self->irq_fd = self->reset_fd = self->spi_fd = -1;
}

static void
cb_open (FpImageDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  const gchar *spidev = fpi_device_get_udev_data (FP_DEVICE (dev), FPI_DEVICE_UDEV_SUBTYPE_SPIDEV);
  GError *error = NULL;
  int chip_fd;

  self->spi_fd = open (spidev, O_RDWR | O_CLOEXEC);
  if (self->spi_fd < 0)
    {
      g_set_error (&error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Unable to open %s: %s", spidev, g_strerror (errno));
      goto out;
    }

  if (!cb_configure_bus (self, &error))
    goto out;

  chip_fd = gpio_open_chip (&error);
  if (chip_fd < 0)
    goto out;

  self->reset_fd = gpio_request_line (chip_fd, CB_GPIO_RESET, TRUE, TRUE, &error);
  if (self->reset_fd >= 0)
    self->irq_fd = gpio_request_line (chip_fd, CB_GPIO_IRQ, FALSE, FALSE, &error);
  close (chip_fd);

  if (self->image == NULL)
    self->image = g_malloc0 (CB_IMG_SIZE);

out:
  if (error)
    close_fds (self);
  fpi_image_device_open_complete (dev, error);
}

static void
cb_close (FpImageDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  close_fds (self);
  fpi_image_device_close_complete (dev, NULL);
}

static void
fpi_device_canvasbio_spi_init (FpiDeviceCanvasbioSpi *self)
{
  self->spi_fd = -1;
  self->reset_fd = -1;
  self->irq_fd = -1;
}

static void
fpi_device_canvasbio_spi_finalize (GObject *object)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (object);

  g_clear_pointer (&self->image, g_free);
  G_OBJECT_CLASS (fpi_device_canvasbio_spi_parent_class)->finalize (object);
}

static void
fpi_device_canvasbio_spi_class_init (FpiDeviceCanvasbioSpiClass *klass)
{
  FpDeviceClass *dev_class = FP_DEVICE_CLASS (klass);
  FpImageDeviceClass *img_class = FP_IMAGE_DEVICE_CLASS (klass);

  dev_class->id = "canvasbio_spi";
  dev_class->full_name = "CanvasBio CB2100 Fingerprint Sensor";
  dev_class->type = FP_DEVICE_TYPE_UDEV;
  dev_class->id_table = id_table;
  dev_class->scan_type = FP_SCAN_TYPE_PRESS;
  /* Small sensor (about 5.6 x 4.8 mm): take many touches to cover the finger. */
  dev_class->nr_enroll_stages = 15;

  img_class->img_width = CB_IMG_WIDTH;
  img_class->img_height = CB_IMG_HEIGHT;
  img_class->bz3_threshold = 24;
  img_class->img_open = cb_open;
  img_class->img_close = cb_close;
  img_class->activate = cb_activate;
  img_class->deactivate = cb_deactivate;
  img_class->change_state = cb_change_state;

  G_OBJECT_CLASS (klass)->finalize = fpi_device_canvasbio_spi_finalize;
}
