#include "settings_work_fake.h"

#include <zephyr/kernel.h>
#include <zephyr/ztest.h>

static struct k_work *pending;
static bool defer_work;
static int submit_error;

void zf_test_settings_work_reset(void)
{
	zassert_is_null(pending);
	defer_work = false;
	submit_error = 0;
}

void zf_test_settings_work_defer(bool defer)
{
	defer_work = defer;
}

void zf_test_settings_work_fail(int error)
{
	submit_error = error;
}

void zf_test_settings_work_run(void)
{
	struct k_work *work = pending;

	zassert_not_null(work);
	pending = NULL;
	work->handler(work);
}

void zf_test_settings_queue_start(struct k_work_q *queue, k_thread_stack_t *stack, size_t stack_size,
				  int priority, const struct k_work_queue_config *config)
{
	ARG_UNUSED(queue);
	ARG_UNUSED(stack);
	ARG_UNUSED(stack_size);
	ARG_UNUSED(priority);
	ARG_UNUSED(config);
}

int zf_test_settings_queue_submit(struct k_work_q *queue, struct k_work *work)
{
	ARG_UNUSED(queue);
	if (submit_error) {
		return submit_error;
	}
	zassert_is_null(pending);
	pending = work;
	if (!defer_work) {
		zf_test_settings_work_run();
	}
	return 1;
}
