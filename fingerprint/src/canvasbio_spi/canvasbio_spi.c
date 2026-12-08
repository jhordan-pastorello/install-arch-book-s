/*
 * CanvasBio CB2100 SPI fingerprint sensor driver for libfprint
 *
 * Found in the Samsung Galaxy Book S (Lakefield), ACPI HID "CB2100".
 * Protocol worked out from the Windows driver (CanvasBioFingerprintDriver.dll
 * 3.2.32.882) and the CB2000 USB protocol notes; the CB2000 is the same sensor
 * family behind a USB bridge.
 *
 * The sensor is too small for libfprint's minutiae matcher (NBIS finds a
 * handful of minutiae per frame), so matching uses the CB2000 engine by
 * Kristofer Pagnussat (cb2000_engine*.c, LGPL-2.1-or-later), which takes the
 * frame size as a parameter.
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
#include "cb2000_engine.h"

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

/* Print data: (version, width, height, engine template). */
#define CB_PRINT_FORMAT  "(uqq@ay)"
#define CB_PRINT_VERSION 1u

typedef enum {
  CB_RESULT_NONE,     /* nothing to report (enroll progress already sent) */
  CB_RESULT_MATCH,
  CB_RESULT_NO_MATCH,
  CB_RESULT_RETRY,
  CB_RESULT_ERROR,
} CbResult;

struct _FpiDeviceCanvasbioSpi
{
  FpDevice                parent;

  int                     spi_fd;
  int                     reset_fd;
  int                     irq_fd;

  guint                   tries;
  guint                   polls;
  guint8                 *image;          /* raw frame from the sensor */
  guint8                 *frame;          /* filtered frame */

  Cb2000EngineEnrollment  enrollment;
  guint                   last_match;
  CbResult                result;
  FpDeviceRetry           retry;
  FpPrint                *match;
  GError                 *error;
};

G_DECLARE_FINAL_TYPE (FpiDeviceCanvasbioSpi, fpi_device_canvasbio_spi, FPI,
                      DEVICE_CANVASBIO_SPI, FpDevice);
G_DEFINE_TYPE (FpiDeviceCanvasbioSpi, fpi_device_canvasbio_spi, FP_TYPE_DEVICE);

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

/* --------------------------------------------------------------- Image */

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

/* ---------------------------------------------------------------- Prints */

static void
print_store (FpPrint *print, const GByteArray *tmpl)
{
  GVariant *bytes = g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, tmpl->data, tmpl->len, 1);
  GVariant *data = g_variant_new (CB_PRINT_FORMAT, CB_PRINT_VERSION,
                                  (guint16) CB_IMG_WIDTH, (guint16) CB_IMG_HEIGHT, bytes);

  fpi_print_set_type (print, FPI_PRINT_RAW);
  g_object_set (print, "fpi-data", data, NULL);
}

static GBytes *
print_load (FpPrint *print)
{
  g_autoptr(GVariant) data = NULL;
  g_autoptr(GVariant) bytes = NULL;
  guint32 version;
  guint16 w, h;
  gconstpointer p;
  gsize len;

  g_object_get (print, "fpi-data", &data, NULL);
  if (!data || !g_variant_check_format_string (data, CB_PRINT_FORMAT, FALSE))
    return NULL;

  g_variant_get (data, CB_PRINT_FORMAT, &version, &w, &h, &bytes);
  if (version != CB_PRINT_VERSION || w != CB_IMG_WIDTH || h != CB_IMG_HEIGHT)
    return NULL;

  p = g_variant_get_fixed_array (bytes, &len, 1);
  if (len == 0)
    return NULL;

  return g_bytes_new (p, len);
}

static FpDeviceRetry
reject_to_retry (gint reject)
{
  switch (reject)
    {
    case CB2000_ENGINE_REJECT_TOO_HIGH:
    case CB2000_ENGINE_REJECT_TOO_LOW:
    case CB2000_ENGINE_REJECT_TOO_LEFT:
    case CB2000_ENGINE_REJECT_TOO_RIGHT:
      return FP_DEVICE_RETRY_CENTER_FINGER;

    case CB2000_ENGINE_REJECT_TOO_FAST:
      return FP_DEVICE_RETRY_TOO_FAST;

    default:
      return FP_DEVICE_RETRY_GENERAL;
    }
}

/* ------------------------------------------------------------ Matching */

static void
set_retry (FpiDeviceCanvasbioSpi *self, FpDeviceRetry retry)
{
  self->result = CB_RESULT_RETRY;
  self->retry = retry;
}

static void
process_enroll (FpiDeviceCanvasbioSpi *self, const guint8 *frame)
{
  FpDevice *dev = FP_DEVICE (self);
  gint reject = CB2000_ENGINE_REJECT_NONE;
  gint before = self->enrollment.count;
  Cb2000EngineEnroll r;

  r = cb2000_engine_enroll_touch (&self->enrollment, frame, 1,
                                  CB_IMG_WIDTH, CB_IMG_HEIGHT, &reject);
  fp_dbg ("enroll: result %d reject %d samples %d/%d", r, reject,
          self->enrollment.count, CB2000_ENGINE_ENROLL_SAMPLES);

  self->result = CB_RESULT_NONE;
  switch (r)
    {
    case CB2000_ENGINE_ENROLL_MORE:
      if (self->enrollment.count > before)
        fpi_device_enroll_progress (dev, self->enrollment.count, NULL, NULL);
      break;

    case CB2000_ENGINE_ENROLL_COMPLETE:
      break;

    case CB2000_ENGINE_ENROLL_RETRY:
      fpi_device_enroll_progress (dev, self->enrollment.count, NULL,
                                  fpi_device_retry_new (reject_to_retry (reject)));
      break;

    case CB2000_ENGINE_ENROLL_MOVE_FINGER:
      fpi_device_enroll_progress (dev, self->enrollment.count, NULL,
                                  fpi_device_retry_new_msg (FP_DEVICE_RETRY_CENTER_FINGER,
                                                            "Move the finger to place another part of it on the sensor."));
      break;
    }
}

static void
process_match (FpiDeviceCanvasbioSpi *self, const guint8 *frame)
{
  FpDevice *dev = FP_DEVICE (self);
  g_autoptr(GPtrArray) gallery = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
  g_autoptr(GPtrArray) prints = g_ptr_array_new ();
  gint reject = CB2000_ENGINE_REJECT_NONE;
  gint matched = -1;
  guint unreadable = 0;
  Cb2000EngineMatch r;
  guint i;

  if (fpi_device_get_current_action (dev) == FPI_DEVICE_ACTION_VERIFY)
    {
      FpPrint *print = NULL;
      GBytes *t;

      fpi_device_get_verify_data (dev, &print);
      if ((t = print_load (print)))
        {
          g_ptr_array_add (gallery, t);
          g_ptr_array_add (prints, print);
        }
      else
        {
          unreadable++;
        }
    }
  else
    {
      GPtrArray *candidates = NULL;

      fpi_device_get_identify_data (dev, &candidates);
      for (i = 0; candidates && i < candidates->len; i++)
        {
          FpPrint *print = g_ptr_array_index (candidates, i);
          GBytes *t = print_load (print);

          if (t)
            {
              g_ptr_array_add (gallery, t);
              g_ptr_array_add (prints, print);
            }
          else
            {
              unreadable++;
            }
        }
    }

  /* fprintd identifies against the stored prints before an enrollment
   * (duplicate check); with nothing stored that is simply no match. */
  if (gallery->len == 0 && unreadable == 0)
    {
      self->result = CB_RESULT_NO_MATCH;
      return;
    }

  if (gallery->len == 0)
    {
      self->result = CB_RESULT_ERROR;
      self->error = fpi_device_error_new_msg (FP_DEVICE_ERROR_DATA_INVALID,
                                              "No enrolled print can be read by this driver");
      return;
    }

  if (self->last_match >= gallery->len)
    self->last_match = 0;

  r = cb2000_engine_identify (gallery, frame, 1, CB_IMG_WIDTH, CB_IMG_HEIGHT,
                              &self->last_match, &matched, &reject);
  fp_dbg ("match: result %d matched %d reject %d", r, matched, reject);

  switch (r)
    {
    case CB2000_ENGINE_MATCH_FOUND:
      self->result = CB_RESULT_MATCH;
      g_set_object (&self->match, g_ptr_array_index (prints, matched));
      break;

    case CB2000_ENGINE_MATCH_RETRY:
      set_retry (self, reject_to_retry (reject));
      break;

    case CB2000_ENGINE_MATCH_NONE:
    default:
      self->result = CB_RESULT_NO_MATCH;
      break;
    }
}

/* Reports the touch now; the action completes after the finger lifts. */
static void
report_result (FpiDeviceCanvasbioSpi *self)
{
  FpDevice *dev = FP_DEVICE (self);
  FpiDeviceAction action = fpi_device_get_current_action (dev);

  if (action == FPI_DEVICE_ACTION_VERIFY)
    {
      if (self->result == CB_RESULT_MATCH)
        fpi_device_verify_report (dev, FPI_MATCH_SUCCESS, NULL, NULL);
      else if (self->result == CB_RESULT_NO_MATCH)
        fpi_device_verify_report (dev, FPI_MATCH_FAIL, NULL, NULL);
      else if (self->result == CB_RESULT_RETRY)
        fpi_device_verify_report (dev, FPI_MATCH_ERROR, NULL, fpi_device_retry_new (self->retry));
    }
  else if (action == FPI_DEVICE_ACTION_IDENTIFY)
    {
      if (self->result == CB_RESULT_MATCH)
        fpi_device_identify_report (dev, self->match, NULL, NULL);
      else if (self->result == CB_RESULT_NO_MATCH)
        fpi_device_identify_report (dev, NULL, NULL, NULL);
      else if (self->result == CB_RESULT_RETRY)
        fpi_device_identify_report (dev, NULL, NULL, fpi_device_retry_new (self->retry));
    }
}

/* ----------------------------------------------------------------- Cycle */

/*
 * One touch: arm the detection, wait for the finger, capture, give the frame
 * to the engine, report, then wait for the finger to lift. Enrollment runs
 * cycles until the engine has its 15 samples.
 */
enum {
  CYC_ARM,
  CYC_ARM_STATUS,
  CYC_ARM_DONE,
  CYC_POLL,
  CYC_SETTLE,
  CYC_MODE,
  CYC_EXPOSURE,
  CYC_READ,
  CYC_PROCESS,
  CYC_LIFT_ARM,
  CYC_LIFT_STATUS,
  CYC_LIFT_DONE,
  CYC_LIFT_CHECK,
  CYC_NSTATES,
};

#define FAIL_IF(cond) \
  G_STMT_START { if (!(cond)) { fpi_ssm_mark_failed (ssm, error); return; } } G_STMT_END

static void start_cycle (FpiDeviceCanvasbioSpi *self);

static void
image_read_cb (FpiSpiTransfer *transfer, FpDevice *dev, gpointer user_data, GError *error)
{
  if (error)
    fpi_ssm_mark_failed (transfer->ssm, error);
  else
    fpi_ssm_next_state (transfer->ssm);
}

static void
cycle_ssm (FpiSsm *ssm, FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  FpiDeviceAction action = fpi_device_get_current_action (dev);
  GError *error = NULL;
  FpiSpiTransfer *xfer;
  guint dark;
  int state = fpi_ssm_get_cur_state (ssm);

  /* Until the touch is reported a cancel ends the action at once; while
   * waiting for the lift it only cuts the wait short. */
  if (fpi_device_action_is_cancelled (dev))
    {
      if (state < CYC_LIFT_ARM)
        {
          fpi_ssm_mark_failed (ssm, g_error_new (G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled"));
          return;
        }
      fpi_ssm_mark_completed (ssm);
      return;
    }

  switch (state)
    {
    case CYC_ARM:
      FAIL_IF (cb_arm_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 20);
      break;

    case CYC_ARM_STATUS:
      FAIL_IF (cb_arm_part2 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 14);
      break;

    case CYC_ARM_DONE:
      FAIL_IF (cb_arm_part3 (self, &error));
      if (self->polls == 0)
        fpi_device_report_finger_status_changes (dev, FP_FINGER_STATUS_NEEDED, FP_FINGER_STATUS_NONE);
      self->polls = 1;
      fpi_ssm_next_state (ssm);
      break;

    case CYC_POLL:
      if (gpio_get (self->irq_fd))
        {
          fpi_device_report_finger_status_changes (dev, FP_FINGER_STATUS_PRESENT, FP_FINGER_STATUS_NEEDED);
          self->tries = 0;
          fpi_ssm_next_state (ssm);
          return;
        }
      /* Re-arm now and then, as the tested capture loop did. */
      if (++self->polls % CB_REARM_POLLS == 0)
        fpi_ssm_jump_to_state (ssm, CYC_ARM);
      else
        fpi_ssm_jump_to_state_delayed (ssm, CYC_POLL, CB_POLL_MS);
      break;

    case CYC_SETTLE:
      /* The detection fires on first contact; give the finger time to settle. */
      fpi_ssm_next_state_delayed (ssm, CB_SETTLE_MS);
      break;

    case CYC_MODE:
      FAIL_IF (cb_capture_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 12);
      break;

    case CYC_EXPOSURE:
      FAIL_IF (cb_capture_part2 (self, &error));
      fpi_ssm_next_state (ssm);
      break;

    case CYC_READ:
      xfer = fpi_spi_transfer_new (dev, self->spi_fd);
      xfer->ssm = ssm;
      fpi_spi_transfer_write (xfer, 3);
      xfer->buffer_wr[0] = 0xa8;
      xfer->buffer_wr[1] = CB_REG_IMAGE;
      xfer->buffer_wr[2] = 0x00;
      fpi_spi_transfer_read_full (xfer, self->image, CB_IMG_SIZE, NULL);
      fpi_spi_transfer_submit (xfer, NULL, image_read_cb, NULL);
      break;

    case CYC_PROCESS:
      dark = dark_percent (self->image);
      fp_dbg ("capture try %u: %u%% dark", self->tries, dark);
      if (dark > CB_MAX_DARK_PERCENT && ++self->tries < CB_CAPTURE_TRIES)
        {
          fpi_ssm_jump_to_state (ssm, CYC_SETTLE);
          return;
        }

      median_vertical (self->image, self->frame);
      self->result = CB_RESULT_NONE;

      if (action == FPI_DEVICE_ACTION_CAPTURE)
        {
          FpImage *img = fp_image_new (CB_IMG_WIDTH, CB_IMG_HEIGHT);

          memcpy (img->data, self->frame, CB_IMG_SIZE);
          img->ppmm = 20.0;
          fpi_device_capture_complete (dev, img, NULL);
          fpi_ssm_mark_completed (ssm);
          return;
        }
      else
        {
          guint8 inverted[CB_IMG_SIZE];
          guint i;

          /* The engine expects the CB2000's polarity: bright ridges. */
          for (i = 0; i < CB_IMG_SIZE; i++)
            inverted[i] = 255 - self->frame[i];

          if (dark > CB_MAX_DARK_PERCENT)
            {
              if (action == FPI_DEVICE_ACTION_ENROLL)
                fpi_device_enroll_progress (dev, self->enrollment.count, NULL,
                                            fpi_device_retry_new (FP_DEVICE_RETRY_CENTER_FINGER));
              else
                set_retry (self, FP_DEVICE_RETRY_CENTER_FINGER);
            }
          else if (action == FPI_DEVICE_ACTION_ENROLL)
            {
              process_enroll (self, inverted);
            }
          else
            {
              process_match (self, inverted);
            }
          report_result (self);
        }
      fpi_ssm_next_state (ssm);
      break;

    case CYC_LIFT_ARM:
      /* In image mode the IRQ line does not follow the finger, so re-arm the
       * detection and see whether it fires again. */
      FAIL_IF (cb_idle (self, &error));
      FAIL_IF (cb_arm_part1 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 20);
      break;

    case CYC_LIFT_STATUS:
      FAIL_IF (cb_arm_part2 (self, &error));
      fpi_ssm_next_state_delayed (ssm, 14);
      break;

    case CYC_LIFT_DONE:
      FAIL_IF (cb_arm_part3 (self, &error));
      fpi_ssm_next_state_delayed (ssm, CB_FINGER_OFF_WAIT_MS);
      break;

    case CYC_LIFT_CHECK:
      if (gpio_get (self->irq_fd))
        {
          fpi_ssm_jump_to_state_delayed (ssm, CYC_LIFT_ARM, 50);
          return;
        }
      fpi_device_report_finger_status_changes (dev, FP_FINGER_STATUS_NONE, FP_FINGER_STATUS_PRESENT);
      fpi_ssm_mark_completed (ssm);
      break;
    }
}

static void
cycle_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  FpiDeviceAction action = fpi_device_get_current_action (dev);
  g_autoptr(GError) idle_err = NULL;

  if (!cb_idle (self, &idle_err))
    fp_warn ("Failed to idle sensor: %s", idle_err->message);

  if (error)
    {
      if (action == FPI_DEVICE_ACTION_ENROLL)
        cb2000_engine_enrollment_clear (&self->enrollment);
      fpi_device_action_error (dev, error);
      return;
    }

  if (action == FPI_DEVICE_ACTION_ENROLL)
    {
      if (self->enrollment.count >= CB2000_ENGINE_ENROLL_SAMPLES)
        {
          FpPrint *print = NULL;

          fpi_device_get_enroll_data (dev, &print);
          print_store (print, self->enrollment.tmpl);
          cb2000_engine_enrollment_clear (&self->enrollment);
          fpi_device_enroll_complete (dev, g_object_ref (print), NULL);
        }
      else if (fpi_device_action_is_cancelled (dev))
        {
          cb2000_engine_enrollment_clear (&self->enrollment);
          fpi_device_enroll_complete (dev, NULL,
                                      g_error_new (G_IO_ERROR, G_IO_ERROR_CANCELLED, "Cancelled"));
        }
      else
        {
          start_cycle (self);
        }
    }
  else if (action == FPI_DEVICE_ACTION_VERIFY)
    {
      if (self->result == CB_RESULT_ERROR)
        fpi_device_verify_complete (dev, g_steal_pointer (&self->error));
      else
        fpi_device_verify_complete (dev, NULL);
    }
  else if (action == FPI_DEVICE_ACTION_IDENTIFY)
    {
      g_clear_object (&self->match);
      if (self->result == CB_RESULT_ERROR)
        fpi_device_identify_complete (dev, g_steal_pointer (&self->error));
      else
        fpi_device_identify_complete (dev, NULL);
    }
  /* capture: completed when the image was read */
}

static void
start_cycle (FpiDeviceCanvasbioSpi *self)
{
  FpiSsm *ssm = fpi_ssm_new_full (FP_DEVICE (self), cycle_ssm, CYC_NSTATES, CYC_NSTATES, "cycle");

  fpi_ssm_silence_debug (ssm);
  self->polls = 0;
  fpi_ssm_start (ssm, cycle_done);
}

static void
dev_enroll (FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);

  cb2000_engine_enrollment_clear (&self->enrollment);
  cb2000_engine_enrollment_init (&self->enrollment);
  start_cycle (self);
}

static void
dev_match (FpDevice *dev)
{
  start_cycle (FPI_DEVICE_CANVASBIO_SPI (dev));
}

static void
dev_cancel (FpDevice *dev)
{
  /* The cycle checks fpi_device_action_is_cancelled() at every step. */
}

/* ------------------------------------------------------------ Open/close */

enum {
  ACT_RESET_LOW,
  ACT_RESET_HIGH,
  ACT_INIT,
  ACT_POWER_CHECK,
  ACT_NSTATES,
};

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
open_done (FpiSsm *ssm, FpDevice *dev, GError *error)
{
  if (error)
    close_fds (FPI_DEVICE_CANVASBIO_SPI (dev));
  fpi_device_open_complete (dev, error);
}

static void
dev_open (FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  const gchar *spidev = fpi_device_get_udev_data (dev, FPI_DEVICE_UDEV_SUBTYPE_SPIDEV);
  GError *error = NULL;
  int chip_fd;

  self->spi_fd = open (spidev, O_RDWR | O_CLOEXEC);
  if (self->spi_fd < 0)
    {
      g_set_error (&error, G_IO_ERROR, g_io_error_from_errno (errno),
                   "Unable to open %s: %s", spidev, g_strerror (errno));
      goto fail;
    }

  if (!cb_configure_bus (self, &error))
    goto fail;

  chip_fd = gpio_open_chip (&error);
  if (chip_fd < 0)
    goto fail;

  self->reset_fd = gpio_request_line (chip_fd, CB_GPIO_RESET, TRUE, TRUE, &error);
  if (self->reset_fd >= 0)
    self->irq_fd = gpio_request_line (chip_fd, CB_GPIO_IRQ, FALSE, FALSE, &error);
  close (chip_fd);
  if (error)
    goto fail;

  if (self->image == NULL)
    {
      self->image = g_malloc0 (CB_IMG_SIZE);
      self->frame = g_malloc0 (CB_IMG_SIZE);
    }

  fpi_ssm_start (fpi_ssm_new_full (dev, activate_ssm, ACT_NSTATES, ACT_NSTATES, "activate"),
                 open_done);
  return;

fail:
  close_fds (self);
  fpi_device_open_complete (dev, error);
}

static void
dev_close (FpDevice *dev)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (dev);
  g_autoptr(GError) error = NULL;

  if (self->spi_fd >= 0 && !cb_idle (self, &error))
    fp_dbg ("idle on close failed: %s", error->message);
  close_fds (self);
  fpi_device_close_complete (dev, NULL);
}

static void
fpi_device_canvasbio_spi_init (FpiDeviceCanvasbioSpi *self)
{
  self->spi_fd = -1;
  self->reset_fd = -1;
  self->irq_fd = -1;
  cb2000_engine_enrollment_init (&self->enrollment);
}

static void
fpi_device_canvasbio_spi_finalize (GObject *object)
{
  FpiDeviceCanvasbioSpi *self = FPI_DEVICE_CANVASBIO_SPI (object);

  cb2000_engine_enrollment_clear (&self->enrollment);
  g_clear_object (&self->match);
  g_clear_error (&self->error);
  g_clear_pointer (&self->image, g_free);
  g_clear_pointer (&self->frame, g_free);
  G_OBJECT_CLASS (fpi_device_canvasbio_spi_parent_class)->finalize (object);
}

static void
fpi_device_canvasbio_spi_class_init (FpiDeviceCanvasbioSpiClass *klass)
{
  FpDeviceClass *dev_class = FP_DEVICE_CLASS (klass);

  dev_class->id = "canvasbio_spi";
  dev_class->full_name = "CanvasBio CB2100 Fingerprint Sensor";
  dev_class->type = FP_DEVICE_TYPE_UDEV;
  dev_class->id_table = id_table;
  dev_class->scan_type = FP_SCAN_TYPE_PRESS;
  dev_class->nr_enroll_stages = CB2000_ENGINE_ENROLL_SAMPLES;
  dev_class->temp_hot_seconds = -1;

  dev_class->open = dev_open;
  dev_class->close = dev_close;
  dev_class->enroll = dev_enroll;
  dev_class->verify = dev_match;
  dev_class->identify = dev_match;
  dev_class->capture = dev_match;
  dev_class->cancel = dev_cancel;

  fpi_device_class_auto_initialize_features (dev_class);

  G_OBJECT_CLASS (klass)->finalize = fpi_device_canvasbio_spi_finalize;
}
