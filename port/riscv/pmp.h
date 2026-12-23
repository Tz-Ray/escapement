/* What tasks can touch. */
#ifndef PMP_H
#define PMP_H

#include "../../user/config.h"

void pmp_init(void);
/* From now on, user mode has the rights of this task. */
void pmp_load(const struct esc_task_config *task);

#endif
