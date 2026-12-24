#ifndef MSEEPROM_IOCTL_H
#define MSEEPROM_IOCTL_H
#include <linux/types.h>
#include <linux/ioctl.h>

struct msee_info {
	__u32 size;		/* bytes */
	__u32 pagesize;		/* bytes */
};

#define MSEE_MAGIC	'E'
#define MSEE_GET_INFO	_IOR(MSEE_MAGIC, 0, struct msee_info)
#define MSEE_ERASE	_IO(MSEE_MAGIC, 1)		/* fill whole chip with 0xFF */
#define MSEE_GET_POLLS	_IOR(MSEE_MAGIC, 2, __u32)

#endif
