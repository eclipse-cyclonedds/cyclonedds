#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* Configuration to run the tests on the MPS2 AN500 board in QEMU, a real target needs its own */
#define configCPU_CLOCK_HZ                      25000000
#define configTICK_RATE_HZ                      1000
#define configTICK_TYPE_WIDTH_IN_BITS           TICK_TYPE_WIDTH_32_BITS
#define configMAX_PRIORITIES                    10
#define configMINIMAL_STACK_SIZE                2048
#define configMAX_TASK_NAME_LEN                 16
#define configTOTAL_HEAP_SIZE                   (8 * 1024 * 1024)
#define configUSE_PREEMPTION                    1
#define configUSE_TIME_SLICING                  1
#define configUSE_IDLE_HOOK                     0
#define configUSE_TICK_HOOK                     0
#define configUSE_MALLOC_FAILED_HOOK            1
#define configCHECK_FOR_STACK_OVERFLOW          2
#define configMAX_SYSCALL_INTERRUPT_PRIORITY    0x50

/* Required by Cyclone DDS */
#define configUSE_MUTEXES                       1
#define configUSE_COUNTING_SEMAPHORES           1
#define configUSE_TASK_NOTIFICATIONS            1
#define configUSE_TRACE_FACILITY                1
#define INCLUDE_vTaskSuspend                    1
#define INCLUDE_vTaskDelay                      1
#define INCLUDE_vTaskDelete                     1
#define INCLUDE_uxTaskPriorityGet               1
#define INCLUDE_eTaskGetState                   1
#define INCLUDE_xTaskGetCurrentTaskHandle       1
/* Thread-local storage for each task */
#define configUSE_PICOLIBC_TLS                  1

/* Required by lwIP */
#define configUSE_RECURSIVE_MUTEXES             1

/* Names in the interrupt vector of picolibc */
#define vPortSVCHandler                         arm_svc_isr
#define xPortPendSVHandler                      arm_pendsv_isr
#define xPortSysTickHandler                     arm_systick_isr

void assert_failed(const char *file, int line);
#define configASSERT(x) do { if (!(x)) assert_failed(__FILE__, __LINE__); } while (0)

#endif
