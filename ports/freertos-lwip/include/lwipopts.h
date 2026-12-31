#ifndef LWIPOPTS_H
#define LWIPOPTS_H

/* Minimal configuration to compile Cyclone DDS, a real target needs its own */
#define NO_SYS                  0
#define LWIP_SOCKET             1
#define LWIP_NETCONN            1
#define LWIP_DNS                1
#define LWIP_IGMP               1
#define LWIP_IPV6               1
#define LWIP_SO_RCVBUF          1
#define LWIP_SO_RCVTIMEO        1
#define LWIP_SO_SNDTIMEO        1
#define SO_REUSE                1
#define LWIP_TIMEVAL_PRIVATE    0

#endif
