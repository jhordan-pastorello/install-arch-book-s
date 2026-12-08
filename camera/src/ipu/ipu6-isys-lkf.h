/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Intel Lakefield IPU (PCI 8086:9830) CSI-2 receiver support.
 *
 * Register map and programming sequence from the Windows camera driver
 * (iacamera64.sys) of the Samsung Galaxy Book S, validated on hardware.
 */
#ifndef IPU6_ISYS_LKF_H
#define IPU6_ISYS_LKF_H

#include <linux/types.h>

struct ipu6_isys;
struct ipu6_isys_stream;
struct ipu6_isys_csi2_config;
struct ipu6_isys_csi2_timing;

#define PCI_DEVICE_ID_INTEL_IPU_LKF		0x9830

/* firmware source (stream cfg "src") of the CSI port that carries the sensor */
#define LKF_CSI2_SRC				12

bool ipu6_isys_is_lkf(struct ipu6_isys *isys);
void __iomem *lkf_csi2_rx_base(void __iomem *isys_base, unsigned int src);

void lkf_csi2_port_config(struct ipu6_isys *isys);
int lkf_csi2_phy_set_power(struct ipu6_isys *isys,
			   struct ipu6_isys_csi2_config *cfg,
			   const struct ipu6_isys_csi2_timing *timing, bool on);
void lkf_wait_pending_captures(struct ipu6_isys_stream *stream);

#endif
