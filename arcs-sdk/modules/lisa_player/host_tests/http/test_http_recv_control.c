#include <stdbool.h>
#include <stdio.h>

#include "http_recv_control.h"

#define CHECK(condition)                                                        \
	do {                                                                      \
		if (!(condition)) {                                                \
			fprintf(stderr, "%s:%d: check failed: %s\n",               \
					__FILE__, __LINE__, #condition);                \
			return 1;                                                     \
		}                                                                 \
	} while (0)

static int test_seek_cancel_is_state_only(void)
{
	int cancelled = 0;

	http_recv_request_cancel(&cancelled);
	CHECK(http_recv_is_cancelled(&cancelled));
	return 0;
}

static int test_new_range_clears_seek_cancel(void)
{
	int cancelled = 1;

	http_recv_clear_cancel(&cancelled);
	CHECK(!http_recv_is_cancelled(&cancelled));
	return 0;
}

static int test_poll_budget_preserves_retry_window(void)
{
	CHECK(http_recv_poll_limit(1U) == 10U);
	CHECK(http_recv_poll_limit(6U) == 60U);
	CHECK(http_recv_poll_limit(0U) == 0U);
	return 0;
}

int main(void)
{
	if (test_seek_cancel_is_state_only() != 0 ||
		test_new_range_clears_seek_cancel() != 0 ||
		test_poll_budget_preserves_retry_window() != 0) {
		return 1;
	}
	puts("HTTP receive control host tests passed");
	return 0;
}
