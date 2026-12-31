#include <stdio.h>
#include <zephyr/kernel.h>
#include <zephyr/fatal.h>

#include "tests_config.h"

int cunit_main(int argc, char **argv);

extern char **environ;
static char *cdds_environ[] = {
  (char*)&cdds_xml_config,
  NULL
};

int main(void)
{
    char *args[] = { "tests", NULL };
    environ = cdds_environ;
    printf("CycloneDDS tests (%s)\n", CONFIG_BOARD);
    int ret = cunit_main(1, args);
    printf("PROJECT EXECUTION %s\n", ret == 0 ? "SUCCESSFUL" : "FAILED");
    fflush(stdout);
    /* Causes QEMU to exit */
    k_fatal_halt(0);
    return 0;
}
