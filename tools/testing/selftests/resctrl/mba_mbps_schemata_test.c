// SPDX-License-Identifier: GPL-2.0
#include <fcntl.h>

#include "resctrl.h"

#define TEST_GROUP	"mba_mbps_schemata"
#define TEST_SCHEMATA	TEST_GROUP "/schemata"

static char *read_schemata(int mntfd)
{
	char *contents = NULL;
	size_t len = 0;
	FILE *fp;
	int fd;

	fd = openat(mntfd, TEST_SCHEMATA, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		ksft_perror("open schemata for reading");
		return NULL;
	}

	fp = fdopen(fd, "r");
	if (!fp) {
		ksft_perror("fdopen schemata");
		close(fd);
		return NULL;
	}

	if (getdelim(&contents, &len, '\0', fp) < 0 || ferror(fp)) {
		ksft_print_msg("Could not read schemata\n");
		free(contents);
		contents = NULL;
	}

	fclose(fp);
	return contents;
}

static bool first_mba_domain(const char *schemata, unsigned int *domain,
			     unsigned int *target)
{
	const char *line = schemata;

	do {
		if (sscanf(line, " MB: %u=%u", domain, target) == 2)
			return true;

		line = strchr(line, '\n');
	} while (line && *++line);

	ksft_print_msg("No domain found in the MB schemata line\n");
	return false;
}

static bool write_schemata_raw(int mntfd, const char *schemata, int expected_errno)
{
	size_t len = strlen(schemata);
	int fd, write_errno;
	ssize_t written;

	fd = openat(mntfd, TEST_SCHEMATA, O_WRONLY | O_CLOEXEC);
	if (fd < 0) {
		ksft_perror("open schemata for writing");
		return false;
	}

	written = write(fd, schemata, len);
	write_errno = written < 0 ? errno : 0;
	close(fd);

	if (expected_errno ? written == -1 && write_errno == expected_errno :
	    written == (ssize_t)len)
		return true;

	ksft_print_msg("write(%.*s): returned %zd, errno %d (expected errno %d)\n",
		       (int)len - 1, schemata, written, write_errno, expected_errno);
	return false;
}

static bool test_duplicate_domain(int mntfd)
{
	unsigned int domain, read_domain, target, baseline;
	char *before, *after;
	char input[64];
	bool passed = false;

	before = read_schemata(mntfd);
	if (!before)
		return false;

	if (!first_mba_domain(before, &domain, &target))
		goto out;

	free(before);
	baseline = target == 20000 ? 10000 : 20000;
	snprintf(input, sizeof(input), "MB:%u=%u\n", domain, baseline);
	if (!write_schemata_raw(mntfd, input, 0))
		return false;

	before = read_schemata(mntfd);
	if (!before)
		return false;

	if (!first_mba_domain(before, &read_domain, &target))
		goto out;

	if (read_domain != domain || target != baseline) {
		ksft_print_msg("Expected MB:%u=%u, read MB:%u=%u\n",
			       domain, baseline, read_domain, target);
		goto out;
	}

	snprintf(input, sizeof(input), "MB:%u=30000;%u=40000\n", domain, domain);
	passed = write_schemata_raw(mntfd, input, EINVAL);

	after = read_schemata(mntfd);
	if (!after) {
		passed = false;
		goto out;
	}

	if (strcmp(before, after)) {
		ksft_print_msg("Schemata changed after duplicate write\n");
		passed = false;
	}
	free(after);
out:
	free(before);
	return passed;
}

static int mba_mbps_schemata_run_test(const struct resctrl_test *test,
				      const struct user_params *uparams)
{
	int mntfd, ret;

	mntfd = mount_mba_mbps();
	if (mntfd < 0)
		return mntfd == -EOPNOTSUPP ? KSFT_SKIP : mntfd;

	/*
	 * Use the detached mount as a directory fd. Closing it releases
	 * the test mount without changing the caller's mount table.
	 */
	if (mkdirat(mntfd, TEST_GROUP, 0755)) {
		ret = -1;
		ksft_perror("create test control group");
		goto out;
	}

	ret = test_duplicate_domain(mntfd) ? 0 : -1;
	if (unlinkat(mntfd, TEST_GROUP, AT_REMOVEDIR)) {
		ksft_perror("remove test control group");
		ret = -1;
	}

out:
	close(mntfd);
	return ret;
}

struct resctrl_test mba_mbps_schemata_test = {
	.name = "MBA_MBPS_SCHEMATA",
	.manages_mount = true,
	.run_test = mba_mbps_schemata_run_test,
};
