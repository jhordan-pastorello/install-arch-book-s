// SPDX-License-Identifier: GPL-2.0-only
/*
 * Intel Lakefield IPU (PCI 8086:9830) CSI-2 receiver support.
 *
 * The Lakefield input system is IPU4P-like, but the CSI-2 block sits at
 * ISYS + 0x60000 and is laid out as in the Windows driver (iacamera64.sys):
 *
 *   CSI + 0x9800/0xb800/0xd800/0xf800  per-port GPREGs (A-D):
 *                                      +0x00 SRST, +0x14 PORT_CONFIG
 *   CSI + 0x8000 + (src/4)*0x2000 + (src%4)*0x100
 *                                      D-PHY receiver of firmware source src
 *   CSI + 0x8b00.. / 0xeb00..          per-port IRQ controllers (not used)
 *   buttress + 0x10100/0x1014c/0x10174 + bb*0x100
 *                                      PHY building block CRC/DRC/AFE
 *
 * Bring-up notes (all validated on a Galaxy Book S with a Hi-1A1 sensor):
 *  - CSI2_PORT_CONFIG must be written before the firmware opens the stream;
 *    resetting the port after the stream start breaks the receiver to
 *    backend path (FIFO full, no EOF).
 *  - The firmware cannot flush a stream with captures still queued or with
 *    a frame in progress; see lkf_wait_pending_captures() and the stream off
 *    order in ipu6-isys-csi2.c.
 */

#include <linux/bitfield.h>
#include <linux/bits.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/io.h>
#include <linux/list.h>
#include <linux/minmax.h>
#include <linux/pci.h>
#include <linux/spinlock.h>

#include "ipu6.h"
#include "ipu6-bus.h"
#include "ipu6-isys.h"
#include "ipu6-isys-csi2.h"
#include "ipu6-isys-queue.h"
#include "ipu6-isys-video.h"
#include "ipu6-isys-lkf.h"

#define LKF_CSI_BASE			0x60000
#define LKF_CSI_GPREG(port)		(0x9800 + (port) * 0x2000)
#define LKF_CSI_GPREG_SRST		0x00
#define LKF_CSI_GPREG_PORT_CONFIG	0x14
#define LKF_PORT_CONFIG_NONE		0x1f
/* iacamera64.sys table 0x1400ebb40: slot 0 of a port, up to 4 lanes */
#define LKF_PORT_CONFIG_X4_SLOT0	0x10
#define LKF_SENSOR_PORT			(LKF_CSI2_SRC / 4)	/* port D */
#define LKF_SRST_SRC_BIT(src)		((src) & 1 ? 0x20 : 0x10)

/* receiver registers (offsets relative to the receiver base) */
#define LKF_RX_ENABLE			0x00
#define LKF_RX_NOF_ENABLED_LANES	0x04
#define LKF_RX_CONFIG			0x08
#define LKF_RX_CONFIG_RELEASE_LP11	BIT(0)
#define LKF_RX_CONFIG_NO_BYTE_CLK_GATE	BIT(1)
#define LKF_RX_DLY_CNT_TERMEN_CLANE	0x30
#define LKF_RX_DLY_CNT_SETTLE_CLANE	0x34
#define LKF_RX_DLY_CNT_TERMEN_DLANE(l)	(0x38 + (l) * 8)
#define LKF_RX_DLY_CNT_SETTLE_DLANE(l)	(0x3c + (l) * 8)

/* PHY building block registers in the buttress (CCsiRx::ConfigCRCDRC/BBAFE) */
#define LKF_BB_CRC(bb)			(0x10100 + (bb) * 0x100)
#define LKF_BB_DRC(bb)			(0x1014c + (bb) * 0x100)
#define LKF_BB_AFE(bb)			(0x10174 + (bb) * 0x100)
#define LKF_BB_VAL_MASK			GENMASK(6, 1)
#define LKF_BB_VAL_EN			BIT(0)

/* values of iacamera64.sys table 0x1400ebe40 for source 12, 1 lane */
#define LKF_BB_CRC_VAL			13
#define LKF_BB_DRC_VAL			32
#define LKF_BB_AFE_VAL			0x44104015

/*
 * CCsiRx::ConfigMipiClk takes the link frequency in MHz (Hi-1A1: 379.2 MHz).
 * Below 1 GHz: clk_settle = 1520 - 128000 / f, dat_settle = 1360 - 32000 / f.
 */
#define LKF_RX_FREQ_MHZ			379

bool ipu6_isys_is_lkf(struct ipu6_isys *isys)
{
	return isys->adev->isp->pdev->device == PCI_DEVICE_ID_INTEL_IPU_LKF;
}

void __iomem *lkf_csi2_rx_base(void __iomem *isys_base, unsigned int src)
{
	return isys_base + LKF_CSI_BASE + 0x8000 + (src / 4) * 0x2000 +
	       (src % 4) * 0x100;
}

static void __iomem *lkf_csi(struct ipu6_isys *isys)
{
	return isys->pdata->base + LKF_CSI_BASE;
}

/*
 * CCsi::Prepare: called before every stream open. The port reset is only
 * done when the port was used before (the Windows driver does the same on a
 * repeated Prepare); the first stream after boot must not be reset.
 */
void lkf_csi2_port_config(struct ipu6_isys *isys)
{
	void __iomem *csi = lkf_csi(isys);
	void __iomem *gp = csi + LKF_CSI_GPREG(LKF_SENSOR_PORT);
	static bool used;
	unsigned int p;

	if (used) {
		writel(LKF_SRST_SRC_BIT(LKF_CSI2_SRC), gp + LKF_CSI_GPREG_SRST);
		usleep_range(100, 200);
		writel(0, gp + LKF_CSI_GPREG_SRST);
	}
	used = true;

	for (p = 0; p < 4; p++)
		writel(p == LKF_SENSOR_PORT ? LKF_PORT_CONFIG_X4_SLOT0 :
					      LKF_PORT_CONFIG_NONE,
		       csi + LKF_CSI_GPREG(p) + LKF_CSI_GPREG_PORT_CONFIG);
}

static void lkf_bb_write(void __iomem *reg, u32 val)
{
	u32 v = readl(reg) & ~(LKF_BB_VAL_MASK | LKF_BB_VAL_EN);

	writel(v | FIELD_PREP(LKF_BB_VAL_MASK, val) | LKF_BB_VAL_EN, reg);
}

/* CCsiRx::Start / CCsiRx::Stop */
int lkf_csi2_phy_set_power(struct ipu6_isys *isys,
			   struct ipu6_isys_csi2_config *cfg,
			   const struct ipu6_isys_csi2_timing *timing, bool on)
{
	void __iomem *bt = isys->adev->isp->base;
	void __iomem *rx = isys->csi2[cfg->port].base;
	unsigned int bb = LKF_CSI2_SRC / 2;
	int cs, ds;
	unsigned int l;

	if (!rx)
		return -ENODEV;

	if (!on) {
		writel(0, rx + LKF_RX_ENABLE);
		return 0;
	}

	lkf_bb_write(bt + LKF_BB_CRC(bb), LKF_BB_CRC_VAL);
	lkf_bb_write(bt + LKF_BB_DRC(bb), LKF_BB_DRC_VAL);
	writel(LKF_BB_AFE_VAL, bt + LKF_BB_AFE(bb));
	usleep_range(1000, 2000);

	cs = max(0, 1520 - 128000 / LKF_RX_FREQ_MHZ);
	ds = max(0, 1360 - 32000 / LKF_RX_FREQ_MHZ);
	writel(0, rx + LKF_RX_DLY_CNT_TERMEN_CLANE);
	writel(cs, rx + LKF_RX_DLY_CNT_SETTLE_CLANE);
	for (l = 0; l < cfg->nlanes; l++) {
		writel(0, rx + LKF_RX_DLY_CNT_TERMEN_DLANE(l));
		writel(ds, rx + LKF_RX_DLY_CNT_SETTLE_DLANE(l));
	}

	writel(readl(rx + LKF_RX_CONFIG) | LKF_RX_CONFIG_RELEASE_LP11 |
	       LKF_RX_CONFIG_NO_BYTE_CLK_GATE, rx + LKF_RX_CONFIG);
	writel(cfg->nlanes, rx + LKF_RX_NOF_ENABLED_LANES);
	writel(0, rx + LKF_RX_ENABLE);
	writel(1, rx + LKF_RX_ENABLE);
	usleep_range(1000, 2000);

	return 0;
}

/*
 * The firmware does not cancel queued captures on STREAM_FLUSH: with a
 * capture pending it stops draining the receiver and never acks the flush.
 * Wait (sensor still running) until the firmware has returned all buffers.
 */
void lkf_wait_pending_captures(struct ipu6_isys_stream *stream)
{
	struct ipu6_isys_queue *aq;
	unsigned int t, busy = 0;

	for (t = 0; t < 50; t++) {
		unsigned long flags;

		busy = 0;
		list_for_each_entry(aq, &stream->queues, node) {
			spin_lock_irqsave(&aq->lock, flags);
			busy += !list_empty(&aq->active);
			spin_unlock_irqrestore(&aq->lock, flags);
		}
		if (!busy)
			return;
		msleep(20);
	}
	dev_warn(&stream->isys->adev->auxdev.dev,
		 "stream %u: captures still pending before flush\n",
		 stream->stream_handle);
}
