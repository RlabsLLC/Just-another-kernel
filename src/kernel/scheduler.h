#ifndef SCHEDULER_H
#define SCHEDULER_H

#include <stddef.h>

enum { SCHEDULER_TASK_CAPACITY = 16 };

typedef void (*scheduler_task_fn)(void);

int scheduler_register_task(const char* name, scheduler_task_fn task);
void scheduler_start(void);

#endif
