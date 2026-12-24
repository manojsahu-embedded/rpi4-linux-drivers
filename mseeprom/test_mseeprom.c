// SPDX-License-Identifier: GPL-2.0
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>
#include <sys/ioctl.h>
#include "mseeprom_ioctl.h"

int main(int argc, char **argv)
{
	const char msg[] = "ioctl test";		/* 10 bytes at 120..129: crosses page 128 */
	const off_t off = 120;
	struct msee_info info;
	char buf[32] = {0};
	__u32 polls;
	int fd;

	fd = open("/dev/mseeprom", O_RDWR);
	if (fd < 0) { perror("open"); return 1; }

	if (ioctl(fd, MSEE_GET_INFO, &info)) { perror("MSEE_GET_INFO"); return 1; }
	printf("size %u bytes, page %u bytes\n", info.size, info.pagesize);

	if (pwrite(fd, msg, strlen(msg), off) != (ssize_t)strlen(msg)) { perror("pwrite"); return 1; }
	ioctl(fd, MSEE_GET_POLLS, &polls);
	printf("wrote \"%s\" at %ld, last ACK polls: %u\n", msg, (long)off, polls);

	if (pread(fd, buf, strlen(msg), off) != (ssize_t)strlen(msg)) { perror("pread"); return 1; }
	printf("read back: \"%s\" -> %s\n", buf, strcmp(buf, msg) ? "FAIL" : "OK");

	if (argc > 1 && !strcmp(argv[1], "--erase")) {
		struct timespec t0, t1;
		unsigned char b[256];
		size_t bad = 0;
		ssize_t n;

		clock_gettime(CLOCK_MONOTONIC, &t0);
		if (ioctl(fd, MSEE_ERASE)) { perror("MSEE_ERASE"); return 1; }
		clock_gettime(CLOCK_MONOTONIC, &t1);
		printf("erase took %ld ms\n",
		       (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_nsec - t0.tv_nsec) / 1000000);

		lseek(fd, 0, SEEK_SET);
		while ((n = read(fd, b, sizeof(b))) > 0)
			for (ssize_t i = 0; i < n; i++)
				if (b[i] != 0xff)
					bad++;
		printf("verify: %zu bytes not 0xFF -> %s\n", bad, bad ? "FAIL" : "OK");
	}

	close(fd);
	return 0;
}
