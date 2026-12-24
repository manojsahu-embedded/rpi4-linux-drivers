#ifndef MSCHAR_IOCTL_H
#define MSCHAR_IOCTL_H
#include <linux/ioctl.h>

#define MSCHAR_MAGIC   'M'
#define MSCHAR_CLEAR   _IO(MSCHAR_MAGIC, 0)
#define MSCHAR_GET_LEN _IOR(MSCHAR_MAGIC, 1, unsigned int)

#endif
