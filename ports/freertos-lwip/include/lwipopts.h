#ifndef LWIPOPTS_H
#define LWIPOPTS_H

/* Configuration to run the tests with the loopback interface, a real target needs its own */
#define NO_SYS                          0
#define LWIP_SOCKET                     1
#define LWIP_NETCONN                    1
#define LWIP_DNS                        1
#define LWIP_IGMP                       1
#define LWIP_IPV6                       1
#define LWIP_SO_RCVBUF                  1
#define LWIP_SO_RCVTIMEO                1
#define LWIP_SO_SNDTIMEO                1
#define SO_REUSE                        1
#define LWIP_TIMEVAL_PRIVATE            0

#define LWIP_NETIF_LOOPBACK             1
#define LWIP_LOOPIF_MULTICAST           1

#define MEM_ALIGNMENT                   8
#define MEM_SIZE                        (1024 * 1024)
#define MEMP_NUM_NETCONN                32
#define MEMP_NUM_NETBUF                 256
#define MEMP_NUM_UDP_PCB                32
#define MEMP_NUM_TCPIP_MSG_INPKT        256
#define TCPIP_MBOX_SIZE                 256
#define DEFAULT_UDP_RECVMBOX_SIZE       64
#define DEFAULT_TCP_RECVMBOX_SIZE       64
#define DEFAULT_ACCEPTMBOX_SIZE         8
/* In bytes, the thread-local storage is part of it */
#define TCPIP_THREAD_STACKSIZE          16384
#define TCPIP_THREAD_PRIO               5

#endif
