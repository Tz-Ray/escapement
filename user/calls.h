/* The numbers of the system calls. A call is an `ecall` with its number in a7 and its arguments in a0 to a2. It returns an
 * esc_result in a0 and a message, or 0, in a1, and leaves all other registers alone. No call takes a pointer, so the kernel
 * never touches memory because a task told it to. Assembly includes this file too.
 */
#ifndef ESC_CALLS_H
#define ESC_CALLS_H

#define ESC_CALL_LOCK 0             /* lock, timeout */
#define ESC_CALL_UNLOCK 1           /* lock */
#define ESC_CALL_TAKE 2             /* semaphore, timeout */
#define ESC_CALL_GIVE 3             /* semaphore */
#define ESC_CALL_SEND 4             /* queue, message, timeout */
#define ESC_CALL_RECEIVE 5          /* queue, timeout */
#define ESC_CALL_SLEEP 6            /* ticks */
#define ESC_CALL_SLEEP_UNTIL 7      /* time, low word and high word */
#define ESC_CALL_CLOCK 8            /* returns the time, low word in a0 and high word in a1 */
#define ESC_CALL_YIELD 9
#define ESC_CALL_EXIT 10
#define ESC_CALL_START 11           /* task, priority */
#define ESC_CALL_STOP 12            /* task */
#define ESC_CALL_SET_PRIORITY 13    /* task, priority */
#define ESC_CALL_LAST_FAULT 14      /* task; returns cause, address, pc and number of faults in a1 to a4 */
#define ESC_CALL_ENABLE_INTERRUPT 15 /* source */
#define ESC_CALL_PRINT 16           /* character */

#endif
