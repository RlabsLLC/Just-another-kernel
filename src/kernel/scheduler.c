#include "scheduler.h"

struct scheduler_task {
    const char* name;
    scheduler_task_fn run;
};

static struct scheduler_task tasks[SCHEDULER_TASK_CAPACITY];
static size_t task_count;

int scheduler_register_task(const char* name, scheduler_task_fn task) {
    if (name == 0 || name[0] == '\0' || task == 0 ||
        task_count >= SCHEDULER_TASK_CAPACITY) {
        return -1;
    }

    for (size_t i = 0; i < task_count; i++) {
        if (tasks[i].run == task) {
            return -1;
        }
    }

    tasks[task_count++] = (struct scheduler_task){ name, task };
    return 0;
}

void scheduler_start(void) {
    size_t cursor = 0;
    for (;;) {
        if (task_count == 0) {
            __asm__ volatile ("hlt");
            continue;
        }

        size_t remaining = task_count;
        while (remaining-- != 0) {
            struct scheduler_task task = tasks[cursor];
            cursor = (cursor + 1u) % task_count;
            task.run();
        }

        __asm__ volatile ("hlt");
    }
}
