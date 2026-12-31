#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include <FreeRTOS.h>
#include <task.h>
#include <lwip/tcpip.h>

int test_main(int argc, char **argv);

static const char config[] =
  "<General><MaxMessageSize>1400B</MaxMessageSize></General>"
  "<Internal><MultipleReceiveThreads>false</MultipleReceiveThreads></Internal>";

void assert_failed(const char *file, int line)
{
  printf("%s:%d: assertion failed\n", file, line);
  _Exit(1);
}

void vApplicationMallocFailedHook(void)
{
  printf("out of memory\n");
  _Exit(1);
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *name)
{
  (void)task;
  printf("stack overflow in %s\n", name);
  _Exit(1);
}

int gethostname(char *name, size_t len)
{
  snprintf(name, len, "freertos");
  return 0;
}

int clock_gettime(clockid_t clock, struct timespec *ts)
{
  /* There is no real-time clock, so start at an arbitrary time */
  const TickType_t ticks = xTaskGetTickCount();
  (void)clock;
  ts->tv_sec = 1700000000 + (time_t)(ticks / configTICK_RATE_HZ);
  ts->tv_nsec = (long)(ticks % configTICK_RATE_HZ) * (1000000000 / configTICK_RATE_HZ);
  return 0;
}

static void initialized(void *arg)
{
  xTaskNotifyGive((TaskHandle_t)arg);
}

static void main_task(void *arg)
{
  char *argv[] = { "tests", NULL };
  (void)arg;
  tcpip_init(initialized, xTaskGetCurrentTaskHandle());
  ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
  setenv("CYCLONEDDS_URI", config, 1);
  /* The exit code of QEMU */
  _Exit(test_main(1, argv));
}

int main(void)
{
  xTaskCreate(main_task, "main", 16384, NULL, 1, NULL);
  vTaskStartScheduler();
  return 1;
}
