/* SPDX-License-Identifier: GPL-2.0-only
 * Copyright (c) 2013-2019, The Linux Foundation. All rights reserved.
 */

#ifndef _LINUX_IF_RMNET_H_
#define _LINUX_IF_RMNET_H_

struct rmnet_map_header {
	u8 flags;			/* MAP_CMD_FLAG, MAP_PAD_LEN_MASK */
	u8 mux_id;
	__be16 pkt_len;			/* Length of packet, including pad */
}  __aligned(1);

/* rmnet_map_header flags field:
 *  PAD_LEN:	number of pad bytes following packet data
 *  CMD:	1 = packet contains a MAP command; 0 = packet contains data
 */
#define MAP_PAD_LEN_MASK		GENMASK(5, 0)
#define MAP_CMD_FLAG			BIT(7)

struct rmnet_map_dl_csum_trailer {
	u8 reserved1;
	u8 flags;			/* MAP_CSUM_DL_VALID_FLAG */
	__be16 csum_start_offset;
	__be16 csum_length;
	__be16 csum_value;
} __aligned(1);

/* rmnet_map_dl_csum_trailer flags field:
 *  VALID:	1 = checksum and length valid; 0 = ignore them
 */
#define MAP_CSUM_DL_VALID_FLAG		BIT(0)

struct rmnet_map_ul_csum_header {
	__be16 csum_start_offset;
	__be16 csum_info;		/* MAP_CSUM_UL_* */
} __aligned(1);

/* csum_info field:
 *  OFFSET:	where (offset in bytes) to insert computed checksum
 *  UDP:	1 = UDP checksum (zero checkum means no checksum)
 *  ENABLED:	1 = checksum computation requested
 */
#define MAP_CSUM_UL_OFFSET_MASK		GENMASK(13, 0)
#define MAP_CSUM_UL_UDP_FLAG		BIT(14)
#define MAP_CSUM_UL_ENABLED_FLAG	BIT(15)

/* QMAP v5 checksum offload header */
struct rmnet_map_v5_csum_header {
	__be16 flags;
	__be16 reserved;
};

/* flags field:
 *  NEXT_HDR:	1 = another header follows; 0 = last header
 *  HEADER_TYPE: if NEXT_HDR is 1, next header type
 *  PRIORITY:	1 = priority processing; 0 = otherwise
 *  CSUM_VALID: 1 = checksum is valid (RX) or required (TX); 0 = otherwise
 */
#define MAP_CSUM_V5_NEXT_HDR_FMASK	GENMASK(0, 0)
#define MAP_CSUM_V5_HEADER_TYPE_FMASK	GENMASK(7, 1)
#define MAP_CSUM_V5_PRIORITY_FMASK	GENMASK(13, 13)
#define MAP_CSUM_V5_CSUM_VALID_FMASK	GENMASK(15, 15)

/* Values for the flags header_type field of struct rmnet_map_v5_csum_header */
enum rmnet_map_v5_header_type {
	RMNET_MAP_HEADER_TYPE_UNKNOWN		= 0x0,
	RMNET_MAP_HEADER_TYPE_COALESCING	= 0x1,
	RMNET_MAP_HEADER_TYPE_CSUM_OFFLOAD	= 0x2,
};

#endif /* !(_LINUX_IF_RMNET_H_) */
