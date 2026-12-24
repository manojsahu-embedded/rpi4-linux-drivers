// SPDX-License-Identifier: GPL-2.0
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include "mschar_ioctl.h"

int main(void)
{
	const char *msg = "hello driver";
	char buf[257] = {0};
	unsigned int len = 0;
	ssize_t n;
	int fd;

	fd = open("/dev/mschar", O_RDWR);
	if (fd < 0) { perror("open"); return 1; }

	if (write(fd, msg, strlen(msg)) < 0) { perror("write"); return 1; }

	if (ioctl(fd, MSCHAR_GET_LEN, &len) < 0) { perror("ioctl GET_LEN"); return 1; }
	printf("length after write : %u\n", len);

	n = read(fd, buf, 256);
	if (n < 0) { perror("read"); return 1; }
	printf("read %zd bytes      : %s\n", n, buf);

	if (ioctl(fd, MSCHAR_CLEAR) < 0) { perror("ioctl CLEAR"); return 1; }
	ioctl(fd, MSCHAR_GET_LEN, &len);
	printf("length after clear : %u\n", len);

	close(fd);
	return 0;
}
