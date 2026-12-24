// SPDX-License-Identifier: GPL-2.0
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <time.h>

static double now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

int main(void)
{
	struct pollfd pfd = { .events = POLLIN };
	long n = 0, sum = 0;
	char buf[4096];
	double t0;

	pfd.fd = open("/dev/msadc", O_RDONLY | O_NONBLOCK);
	if (pfd.fd < 0) { perror("open"); return 1; }

	t0 = now();
	while (now() - t0 < 1.0) {
		int r = poll(&pfd, 1, 500);		/* sleep until samples arrive */
		ssize_t len;
		char *s, *line;

		if (r < 0) { perror("poll"); return 1; }
		if (r == 0) { printf("poll timeout: no samples\n"); continue; }

		len = read(pfd.fd, buf, sizeof(buf) - 1);
		if (len < 0) {
			if (errno == EAGAIN)
				continue;
			perror("read");
			return 1;
		}
		buf[len] = '\0';
		for (s = buf; (line = strsep(&s, "\n")) && *line; n++)
			sum += atol(line);
	}
	printf("%ld samples in 1 s, average %ld mV\n", n, n ? sum / n : 0);
	close(pfd.fd);
	return 0;
}
