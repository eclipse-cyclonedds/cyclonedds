// Copyright(c) 2019 to 2022 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include "CUnit/Theory.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/endian.h"
#include "dds/ddsrt/static_assert.h"
#include "dds/ddsi/ddsi_xqos.h"
#include "dds/ddsc/dds_public_impl.h"
#include "dds/ddsi/ddsi_plist.h"
#include "dds/features.h"

#include "ddsi__plist.h"
#include "ddsi__udp.h"
#include "ddsi__tcp.h"
#include "ddsi__tran.h"
#include "ddsi__vendor.h"

#include "mem_ser.h"

CU_Test (ddsi_plist, unalias_copy_merge)
{
  /* one int, one string and one string sequence covers most cases */
  ddsi_plist_t p0, p0memcpy;
  char *p0strs[7];
  ddsi_plist_init_empty (&p0);
  p0.qos.present = DDSI_QP_PARTITION;
  p0.qos.aliased = DDSI_QP_PARTITION;
  p0.qos.partition.n = 3;
  p0.qos.partition.strs = ddsrt_malloc (p0.qos.partition.n * sizeof (*p0.qos.partition.strs));
  p0strs[0] = p0.qos.partition.strs[0] = "aap";
  p0strs[1] = p0.qos.partition.strs[1] = "noot";
  p0strs[2] = p0.qos.partition.strs[2] = "mies";
#ifdef DDS_HAS_SECURITY
  p0.present |= PP_IDENTITY_TOKEN;
  p0.aliased |= PP_IDENTITY_TOKEN;
  p0.identity_token.class_id = "class_id";
  p0.identity_token.properties.n = 2;
  p0.identity_token.properties.props = ddsrt_malloc (p0.identity_token.properties.n * sizeof (*p0.identity_token.properties.props));
  p0.identity_token.properties.props[0].propagate = false;
  p0strs[3] = p0.identity_token.properties.props[0].name = "name0";
  p0strs[4] = p0.identity_token.properties.props[0].value = "value0";
  p0.identity_token.properties.props[1].propagate = true;
  p0strs[5] = p0.identity_token.properties.props[1].name = "name1";
  p0strs[6] = p0.identity_token.properties.props[1].value = "value1";
  p0.identity_token.binary_properties.n = 0;
  p0.identity_token.binary_properties.props = NULL;
#endif
  memcpy (&p0memcpy, &p0, sizeof (p0));

  /* manually alias one, so we can free it*/
  ddsi_plist_t p0alias;
  memcpy (&p0alias, &p0, sizeof (p0));
  p0alias.qos.partition.strs = ddsrt_memdup (p0alias.qos.partition.strs, p0.qos.partition.n * sizeof (*p0.qos.partition.strs));
#ifdef DDS_HAS_SECURITY
  p0alias.identity_token.properties.props = ddsrt_memdup (p0alias.identity_token.properties.props,
                                              p0.identity_token.properties.n * sizeof (*p0.identity_token.properties.props));
#endif
  ddsi_plist_fini (&p0alias);
  CU_ASSERT_MEMEQ (&p0, sizeof (p0), &p0memcpy, sizeof (p0memcpy));
  CU_ASSERT_STREQ (p0.qos.partition.strs[0], p0strs[0]);
  CU_ASSERT_STREQ (p0.qos.partition.strs[1], p0strs[1]);
  CU_ASSERT_STREQ (p0.qos.partition.strs[2], p0strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_STREQ (p0.identity_token.properties.props[0].name,  p0strs[3]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[0].value, p0strs[4]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[1].name,  p0strs[5]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[1].value, p0strs[6]);
#endif

  /* copy an aliased one; the original must be unchanged, the copy unaliased */
  ddsi_plist_t p1;
  ddsi_plist_init_empty (&p1);
  ddsi_plist_copy (&p1, &p0);
  CU_ASSERT_MEMEQ (&p0, sizeof (p0), &p0memcpy, sizeof (p0memcpy));
  CU_ASSERT_EQ (p1.present, p0.present);
  CU_ASSERT_EQ (p1.aliased, 0);
  CU_ASSERT_EQ (p1.qos.present, p0.qos.present);
  CU_ASSERT_EQ (p1.qos.aliased, 0);
  CU_ASSERT_EQ (p1.qos.partition.n, p0.qos.partition.n);
  CU_ASSERT_NEQ (p1.qos.partition.strs, p0.qos.partition.strs);
  CU_ASSERT_NEQ (p1.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_NEQ (p1.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_NEQ (p1.qos.partition.strs[2], p0.qos.partition.strs[2]);
  CU_ASSERT_STREQ (p1.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_STREQ (p1.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_STREQ (p1.qos.partition.strs[2], p0.qos.partition.strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_NEQ (p1.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_STREQ (p1.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_EQ (p1.identity_token.properties.n, p0.identity_token.properties.n);
  CU_ASSERT_NEQ (p1.identity_token.properties.props, p0.identity_token.properties.props);
  CU_ASSERT_NEQ (p1.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_NEQ (p1.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_EQ (p1.identity_token.properties.props[0].propagate, p0.identity_token.properties.props[0].propagate);
  CU_ASSERT_NEQ (p1.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_NEQ (p1.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p1.identity_token.properties.props[1].propagate, p0.identity_token.properties.props[1].propagate);
  CU_ASSERT_STREQ (p1.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_STREQ (p1.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_STREQ (p1.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_STREQ (p1.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p1.identity_token.binary_properties.n, 0);
  CU_ASSERT_EQ (p1.identity_token.binary_properties.props, NULL);
#endif

  /* merge-in missing ones from an aliased copy: original must remain unchanged;
     existing ones should stay without touching "aliased" only new ones are
     added as unaliased ones */
  ddsi_plist_t p2, p2memcpy;
  ddsi_plist_init_empty (&p2);
  memcpy (&p2memcpy, &p2, sizeof (p2));
  ddsi_plist_mergein_missing (&p2, &p0, p0.present, p0.qos.present);
  CU_ASSERT_MEMEQ (&p0, sizeof (p0), &p0memcpy, sizeof (p0memcpy));
  CU_ASSERT_EQ (p2.present, p0.present);
  CU_ASSERT_EQ (p2.aliased, p2memcpy.aliased);
  CU_ASSERT_EQ (p2.qos.present, p0.qos.present);
  CU_ASSERT_EQ (p2.qos.aliased, p2memcpy.qos.aliased);
  CU_ASSERT_EQ (p2.qos.partition.n, p0.qos.partition.n);
  CU_ASSERT_NEQ (p2.qos.partition.strs, p0.qos.partition.strs);
  CU_ASSERT_NEQ (p2.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_NEQ (p2.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_NEQ (p2.qos.partition.strs[2], p0.qos.partition.strs[2]);
  CU_ASSERT_STREQ (p2.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_STREQ (p2.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_STREQ (p2.qos.partition.strs[2], p0.qos.partition.strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_NEQ (p2.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_STREQ (p2.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_EQ (p2.identity_token.properties.n, p0.identity_token.properties.n);
  CU_ASSERT_NEQ (p2.identity_token.properties.props, p0.identity_token.properties.props);
  CU_ASSERT_NEQ (p2.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_NEQ (p2.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_EQ (p2.identity_token.properties.props[0].propagate, p0.identity_token.properties.props[0].propagate);
  CU_ASSERT_NEQ (p2.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_NEQ (p2.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p2.identity_token.properties.props[1].propagate, p0.identity_token.properties.props[1].propagate);
  CU_ASSERT_STREQ (p2.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_STREQ (p2.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_STREQ (p2.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_STREQ (p2.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p2.identity_token.binary_properties.n, 0);
  CU_ASSERT_EQ (p2.identity_token.binary_properties.props, NULL);
#endif

  /* unalias of p0, partition.strs mustn't change, because it, unlike its elements, wasn't aliased */
  ddsi_plist_unalias (&p0);
  CU_ASSERT_EQ (p0.present, p0memcpy.present);
  CU_ASSERT_EQ (p0.aliased, 0);
  CU_ASSERT_EQ (p0.qos.present, p0memcpy.qos.present);
  CU_ASSERT_EQ (p0.qos.aliased, 0);
  CU_ASSERT_EQ (p0.qos.partition.n, p0memcpy.qos.partition.n);
  CU_ASSERT_EQ (p0.qos.partition.strs, p0memcpy.qos.partition.strs);
  CU_ASSERT_NEQ (p0.qos.partition.strs[0], p0strs[0]);
  CU_ASSERT_NEQ (p0.qos.partition.strs[1], p0strs[1]);
  CU_ASSERT_NEQ (p0.qos.partition.strs[2], p0strs[2]);
  CU_ASSERT_STREQ (p0.qos.partition.strs[0], p0strs[0]);
  CU_ASSERT_STREQ (p0.qos.partition.strs[1], p0strs[1]);
  CU_ASSERT_STREQ (p0.qos.partition.strs[2], p0strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_NEQ (p0.identity_token.properties.props[0].name, p0strs[3]);
  CU_ASSERT_NEQ (p0.identity_token.properties.props[0].value, p0strs[4]);
  CU_ASSERT_NEQ (p0.identity_token.properties.props[1].name, p0strs[5]);
  CU_ASSERT_NEQ (p0.identity_token.properties.props[1].value, p0strs[6]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[0].name,  p0strs[3]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[0].value, p0strs[4]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[1].name,  p0strs[5]);
  CU_ASSERT_STREQ (p0.identity_token.properties.props[1].value, p0strs[6]);
#endif

  memcpy (&p0memcpy, &p0, sizeof (p0));

  /* copy an aliased one; the original must be unchanged, the copy unaliased */
  ddsi_plist_t p3;
  ddsi_plist_init_empty (&p3);
  ddsi_plist_copy (&p3, &p0);
  CU_ASSERT_MEMEQ (&p0, sizeof (p0), &p0memcpy, sizeof (p0memcpy));
  CU_ASSERT_EQ (p3.present, p0.present);
  CU_ASSERT_EQ (p3.aliased, 0);
  CU_ASSERT_EQ (p3.qos.present, p0.qos.present);
  CU_ASSERT_EQ (p3.qos.aliased, 0);
  CU_ASSERT_EQ (p3.qos.partition.n, p0.qos.partition.n);
  CU_ASSERT_NEQ (p3.qos.partition.strs, p0.qos.partition.strs);
  CU_ASSERT_NEQ (p3.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_NEQ (p3.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_NEQ (p3.qos.partition.strs[2], p0.qos.partition.strs[2]);
  CU_ASSERT_STREQ (p3.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_STREQ (p3.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_STREQ (p3.qos.partition.strs[2], p0.qos.partition.strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_NEQ (p3.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_STREQ (p3.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_EQ (p3.identity_token.properties.n, p0.identity_token.properties.n);
  CU_ASSERT_NEQ (p3.identity_token.properties.props, p0.identity_token.properties.props);
  CU_ASSERT_NEQ (p3.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_NEQ (p3.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_EQ (p3.identity_token.properties.props[0].propagate, p0.identity_token.properties.props[0].propagate);
  CU_ASSERT_NEQ (p3.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_NEQ (p3.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p3.identity_token.properties.props[1].propagate, p0.identity_token.properties.props[1].propagate);
  CU_ASSERT_STREQ (p3.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_STREQ (p3.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_STREQ (p3.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_STREQ (p3.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p3.identity_token.binary_properties.n, 0);
  CU_ASSERT_EQ (p3.identity_token.binary_properties.props, NULL);
#endif

  /* merge-in missing ones from an aliased copy: original must remain unchanged;
     existing ones should stay without touching "aliased" only new ones are
     added as unaliased ones */
  ddsi_plist_t p4, p4memcpy;
  ddsi_plist_init_empty (&p4);
  memcpy (&p4memcpy, &p4, sizeof (p4));
  ddsi_plist_mergein_missing (&p4, &p0, p0.present, p0.qos.present);
  CU_ASSERT_MEMEQ (&p0, sizeof (p0), &p0memcpy, sizeof (p0memcpy));
  CU_ASSERT_EQ (p4.present, p0.present);
  CU_ASSERT_EQ (p4.aliased, p4memcpy.aliased);
  CU_ASSERT_EQ (p4.qos.present, p0.qos.present);
  CU_ASSERT_EQ (p4.qos.aliased, p4memcpy.qos.aliased);
  CU_ASSERT_EQ (p4.qos.partition.n, p0.qos.partition.n);
  CU_ASSERT_NEQ (p4.qos.partition.strs, p0.qos.partition.strs);
  CU_ASSERT_NEQ (p4.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_NEQ (p4.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_NEQ (p4.qos.partition.strs[2], p0.qos.partition.strs[2]);
  CU_ASSERT_STREQ (p4.qos.partition.strs[0], p0.qos.partition.strs[0]);
  CU_ASSERT_STREQ (p4.qos.partition.strs[1], p0.qos.partition.strs[1]);
  CU_ASSERT_STREQ (p4.qos.partition.strs[2], p0.qos.partition.strs[2]);
#ifdef DDS_HAS_SECURITY
  CU_ASSERT_NEQ (p4.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_STREQ (p4.identity_token.class_id, p0.identity_token.class_id);
  CU_ASSERT_EQ (p4.identity_token.properties.n, p0.identity_token.properties.n);
  CU_ASSERT_NEQ (p4.identity_token.properties.props, p0.identity_token.properties.props);
  CU_ASSERT_NEQ (p4.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_NEQ (p4.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_EQ (p4.identity_token.properties.props[0].propagate, p0.identity_token.properties.props[0].propagate);
  CU_ASSERT_NEQ (p4.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_NEQ (p4.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p4.identity_token.properties.props[1].propagate, p0.identity_token.properties.props[1].propagate);
  CU_ASSERT_STREQ (p4.identity_token.properties.props[0].name, p0.identity_token.properties.props[0].name);
  CU_ASSERT_STREQ (p4.identity_token.properties.props[0].value, p0.identity_token.properties.props[0].value);
  CU_ASSERT_STREQ (p4.identity_token.properties.props[1].name, p0.identity_token.properties.props[1].name);
  CU_ASSERT_STREQ (p4.identity_token.properties.props[1].value, p0.identity_token.properties.props[1].value);
  CU_ASSERT_EQ (p4.identity_token.binary_properties.n, 0);
  CU_ASSERT_EQ (p4.identity_token.binary_properties.props, NULL);
#endif

  ddsi_plist_fini (&p0);
  ddsi_plist_fini (&p1);
  ddsi_plist_fini (&p2);
  ddsi_plist_fini (&p3);
  ddsi_plist_fini (&p4);
}

#define UNKNOWN_KIND 0x33221133
DDSRT_STATIC_ASSERT(
  DDSI_LOCATOR_KIND_UDPv4 != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_TCPv4 != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_UDPv6 != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_TCPv6 != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_PSMX  != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_UDPv4MCGEN != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_RAWETH != UNKNOWN_KIND &&
  DDSI_LOCATOR_KIND_INVALID != UNKNOWN_KIND);
DDSRT_STATIC_ASSERT((DDSI_LOCATOR_KIND_UDPv4 & DDSI_LOCATOR_KIND_TCPv4) == 0);

#define HDR(id, len) SER32BE(((uint32_t)(id) << 16) | (uint32_t)(len))

static void setup (struct ddsi_domaingv *gv, uint32_t factories)
{
  memset (gv, 0, sizeof (*gv));
  dds_log_cfg_init (&gv->logconfig, 0, DDS_LC_TRACE | DDS_LC_PLIST, stdout, stdout);
  if (factories & DDSI_LOCATOR_KIND_UDPv4)
  {
    (void) ddsi_udp_init (gv);
    struct ddsi_tran_factory * const udp = ddsi_factory_find (gv, "udp");
    CU_ASSERT_NEQ_FATAL (udp, NULL);
    udp->m_enable = true;
  }
  if (factories & DDSI_LOCATOR_KIND_TCPv4)
  {
    (void) ddsi_tcp_init (gv);
    struct ddsi_tran_factory * const tcp = ddsi_factory_find (gv, "tcp");
    CU_ASSERT_NEQ_FATAL (tcp, NULL);
    tcp->m_enable = true;
  }
}

static void teardown (struct ddsi_domaingv *gv)
{
  while (gv->ddsi_tran_factories)
  {
    struct ddsi_tran_factory *f = gv->ddsi_tran_factories;
    gv->ddsi_tran_factories = f->m_factory;
    ddsi_factory_free (f);
  }
}

CU_Test (ddsi_plist, type_information_empty, .init = ddsi_plist_init_tables)
{
#ifdef DDS_HAS_TYPELIB
  const unsigned char data[] = {
    HDR (DDSI_PID_TYPE_INFORMATION, 0),
    HDR (DDSI_PID_SENTINEL, 0)
  };
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 5 },
    .vendorid = DDSI_VENDORID_ECLIPSE,
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = data,
    .bufsz = sizeof (data),
    .strict = false
  };
  struct ddsi_domaingv gv;
  setup (&gv, 0);
  ddsi_plist_t plist;
  char *nextafter = NULL;
  // Reject before copying the empty payload: memdup would return NULL, which
  // violates the stream normalizer's non-null buffer contract (checked by UBSan).
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, &nextafter, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  CU_ASSERT_EQ (rc, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (nextafter, NULL);
  if (rc == DDS_RETCODE_OK)
    ddsi_plist_fini (&plist);
  teardown (&gv);
#endif
}

static void empty_parameter_logger (void *arg, const dds_log_data_t *data)
{
  unsigned int *seen = arg;
  const char *p;
  if ((p = strstr (data->message, "PID 1234 len 4 ")) != NULL)
  {
    CU_ASSERT_STREQ (p, "PID 1234 len 4 \"abcd\"\n");
    *seen |= 1;
  }
  else if ((p = strstr (data->message, "PID 15 len 0 ")) != NULL)
  {
    CU_ASSERT_STREQ (p, "PID 15 len 0 \n");
    *seen |= 2;
  }
  else if ((p = strstr (data->message, "invalid, input = ")) != NULL)
  {
    CU_ASSERT_STREQ (p, "invalid, input = \n");
    *seen |= 4;
  }
}

CU_Test (ddsi_plist, empty_parameter_logging, .init = ddsi_plist_init_tables)
{
  const unsigned char data[] = {
    // Print nonempty input first so the empty trace must not reuse its text.
    HDR (0x1234, 4), 'a', 'b', 'c', 'd',
    HDR (DDSI_PID_PROTOCOL_VERSION, 0),
    HDR (DDSI_PID_SENTINEL, 0)
  };
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 5 },
    .vendorid = DDSI_VENDORID_ECLIPSE,
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = data,
    .bufsz = sizeof (data),
    .strict = false
  };
  struct ddsi_domaingv gv;
  setup (&gv, 0);
  unsigned int seen = 0;
  dds_set_log_sink (empty_parameter_logger, &seen);
  dds_set_trace_sink (empty_parameter_logger, &seen);
  ddsi_plist_t plist;
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  dds_set_log_sink (NULL, NULL);
  dds_set_trace_sink (NULL, NULL);
  CU_ASSERT_EQ (rc, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (seen, 7);
  if (rc == DDS_RETCODE_OK)
    ddsi_plist_fini (&plist);
  teardown (&gv);
}

CU_Test (ddsi_plist, locator_lists_reject)
{
  static const uint32_t enabled_kinds[] = {
    0,
    DDSI_LOCATOR_KIND_UDPv4,
    DDSI_LOCATOR_KIND_TCPv4,
    DDSI_LOCATOR_KIND_UDPv4 | DDSI_LOCATOR_KIND_TCPv4
  };
  uint32_t subtest = 0; // particularly useful for setting an ignore count on a breakpoint
  for (size_t enabled_kinds_idx = 0; enabled_kinds_idx < sizeof (enabled_kinds) / sizeof (enabled_kinds[0]); enabled_kinds_idx++)
  {
    const uint32_t factories = enabled_kinds[enabled_kinds_idx];
    struct ddsi_domaingv gv;
    setup (&gv, factories);
    // Do this for each of the "normal" locator parameters - they are handled by the
    // same code and should behave the same but check anyway
    static const uint32_t kinds[] = {
      DDSI_LOCATOR_KIND_UDPv4,
      DDSI_LOCATOR_KIND_TCPv4,
      UNKNOWN_KIND
    };
    for (size_t kindidx = 0; kindidx < sizeof (kinds) / sizeof (kinds[0]); kindidx++)
    {
      const uint32_t kind = kinds[kindidx];
      // plist to be patched (this one is valid)
      // @0...1: pid; @2...3: length; @4...7: kind, @8...11: port, @12...27: address
      enum reject_case { REJ_SHORT_20, REJ_SHORT_23, REJ_PORT_0, REJ_PORT_64k, REJ_GARBAGE } reject_case = REJ_SHORT_20;
      do {
        printf ("subtest %"PRIu32": enabled_kinds = %"PRIx32" kind = %"PRIx32" reject_case = %d\n",
                ++subtest, factories, kind, (int) reject_case);
        unsigned char plist_rej[] = {
          HDR(DDSI_PID_UNICAST_LOCATOR, 24), SER32BE(kind), SER32BE(1), 0,0,0,0, 0,0,0,0, 0,0,0,0, 127,0,0,1,
          HDR(DDSI_PID_SENTINEL, 0)
        };
        switch (reject_case)
        {
          case REJ_SHORT_20: plist_rej[3] = 20; break;
          case REJ_SHORT_23: plist_rej[3] = 23; break;
          case REJ_PORT_0:   plist_rej[11] = 0; break;
          case REJ_PORT_64k: plist_rej[9] = 1; plist_rej[10] = plist_rej[11] = 0; break;
          case REJ_GARBAGE:  plist_rej[12] = 1; break;
        }
        const ddsi_plist_src_t src = {
          .protocol_version = gv.config.protocol_version,
          .vendorid = DDSI_VENDORID_ECLIPSE,
          .encoding = DDSI_RTPS_PL_CDR_BE,
          .buf = plist_rej,
          .bufsz = sizeof (plist_rej),
          .strict = false
        };
        char *nextafter = NULL;
        ddsi_plist_t plist;
        dds_return_t rc = ddsi_plist_init_frommsg (&plist, &nextafter, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
        if (reject_case <= REJ_SHORT_23) {
          // short/invalid lengths => always reject entire plist
          CU_ASSERT_EQ (rc, DDS_RETCODE_BAD_PARAMETER);
        } else if (kind != UNKNOWN_KIND && (factories & kind)) {
          // invalid content: only reject for known & enabled transports
          CU_ASSERT_EQ (rc, DDS_RETCODE_BAD_PARAMETER);
        } else {
          // ignored: locator kind unknown/not enabled, so plist should be accepted but the
          // result should be empty
          CU_ASSERT_EQ (rc, 0);
          CU_ASSERT_EQ ((unsigned char *) nextafter, plist_rej + sizeof (plist_rej));
          CU_ASSERT_EQ (plist.present, 0);
          ddsi_plist_fini (&plist);
        }
      } while (++reject_case <= REJ_GARBAGE);
    }
    teardown (&gv);
  }
}

#define UNKLOCATOR SER32BE(UNKNOWN_KIND), SER32BE(1), SER32BE(0), SER32BE(0), SER32BE(0), SER32BE(0)
#define UDPLOCATOR(a,b,c,d,port) \
  SER32BE(DDSI_LOCATOR_KIND_UDPv4), \
  SER32BE(port), \
  SER32BE(0),SER32BE(0),SER32BE(0), \
  (a),(b),(c),(d)
#define TCPLOCATOR(a,b,c,d,port) \
  SER32BE(DDSI_LOCATOR_KIND_TCPv4), \
  SER32BE(port), \
  SER32BE(0),SER32BE(0),SER32BE(0), \
  (a),(b),(c),(d)

CU_Test (ddsi_plist, ignore_deprecated_locator_parameters, .init = ddsi_plist_init_tables)
{
  const unsigned char data[] = {
    HDR (DDSI_PID_MULTICAST_IPADDRESS, 4), 239,255,0,1,
    HDR (DDSI_PID_DEFAULT_UNICAST_IPADDRESS, 4), 192,0,2,1,
    HDR (DDSI_PID_DEFAULT_UNICAST_PORT, 4), SER32BE (7401),
    HDR (DDSI_PID_METATRAFFIC_UNICAST_IPADDRESS, 4), 192,0,2,2,
    HDR (DDSI_PID_METATRAFFIC_UNICAST_PORT, 4), SER32BE (7410),
    HDR (DDSI_PID_METATRAFFIC_MULTICAST_IPADDRESS, 4), 239,255,0,2,
    HDR (DDSI_PID_METATRAFFIC_MULTICAST_PORT, 4), SER32BE (7400),
    HDR (DDSI_PID_DEFAULT_UNICAST_LOCATOR, 24), UDPLOCATOR (192,0,2,3,7411),
    HDR (DDSI_PID_SENTINEL, 0)
  };
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 5 },
    .vendorid = DDSI_VENDORID_ECLIPSE,
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = data,
    .bufsz = sizeof (data)
  };
  struct ddsi_domaingv gv;
  setup (&gv, DDSI_LOCATOR_KIND_UDPv4);
  ddsi_plist_t plist;
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (plist.present, PP_DEFAULT_UNICAST_LOCATOR);
  CU_ASSERT_EQ_FATAL (plist.default_unicast_locators.n, 1);
  const struct ddsi_locators_one *node = plist.default_unicast_locators.first;
  const unsigned char address[16] = { [12] = 192, 0, 2, 3 };
  CU_ASSERT_NEQ_FATAL (node, NULL);
  CU_ASSERT_EQ (node->loc.kind, DDSI_LOCATOR_KIND_UDPv4);
  CU_ASSERT_EQ (node->loc.port, 7411);
  CU_ASSERT_MEMEQ (node->loc.address, sizeof (node->loc.address), address, sizeof (address));
  CU_ASSERT_EQ (node->next, NULL);
  ddsi_plist_fini (&plist);
  teardown (&gv);
}

CU_Test (ddsi_plist, locator_lists_accept)
{
  static const uint32_t enabled_kinds[] = {
    0,
    DDSI_LOCATOR_KIND_UDPv4,
    DDSI_LOCATOR_KIND_TCPv4,
    DDSI_LOCATOR_KIND_UDPv4 | DDSI_LOCATOR_KIND_TCPv4
  };
  for (size_t enabled_kinds_idx = 0; enabled_kinds_idx < sizeof (enabled_kinds) / sizeof (enabled_kinds[0]); enabled_kinds_idx++)
  {
    const uint32_t factories = enabled_kinds[enabled_kinds_idx];
    struct ddsi_domaingv gv;
    setup (&gv, factories);
    static const struct {
      uint16_t pid;
      uint64_t pp_flag;
      size_t pp_offset;
    } pids[] = {
      { DDSI_PID_UNICAST_LOCATOR, PP_UNICAST_LOCATOR, offsetof (ddsi_plist_t, unicast_locators) },
      { DDSI_PID_MULTICAST_LOCATOR, PP_MULTICAST_LOCATOR, offsetof (ddsi_plist_t, multicast_locators) },
      { DDSI_PID_DEFAULT_UNICAST_LOCATOR, PP_DEFAULT_UNICAST_LOCATOR, offsetof (ddsi_plist_t, default_unicast_locators) },
      { DDSI_PID_DEFAULT_MULTICAST_LOCATOR, PP_DEFAULT_MULTICAST_LOCATOR, offsetof (ddsi_plist_t, default_multicast_locators) },
      { DDSI_PID_METATRAFFIC_UNICAST_LOCATOR, PP_METATRAFFIC_UNICAST_LOCATOR, offsetof (ddsi_plist_t, metatraffic_unicast_locators) },
      { DDSI_PID_METATRAFFIC_MULTICAST_LOCATOR, PP_METATRAFFIC_MULTICAST_LOCATOR, offsetof (ddsi_plist_t, metatraffic_multicast_locators) }
    };
    for (size_t pididx = 0; pididx < sizeof (pids) / sizeof (pids[0]); pididx++)
    {
      const size_t pid1idx = (pididx == (sizeof (pids) / sizeof (pids[0]) - 1)) ? 0 : pididx + 1;
      const uint16_t pid = pids[pididx].pid;
      const uint16_t pid1 = pids[pid1idx].pid;
      const unsigned char plist_ok[] = {
        HDR (pid,  24), UDPLOCATOR (127,0,0, 1, 1), // accept if UDP enabled
        HDR (pid1, 24), UDPLOCATOR (127,0,0, 2, 1),
        HDR (pid,  24), TCPLOCATOR (127,0,0, 3, 1), // accept if TCP enabled
        HDR (pid1, 24), TCPLOCATOR (127,0,0, 4, 1),
        HDR (pid,  24), UDPLOCATOR (127,0,0, 5, 1), // accept if UDP enabled (for list construction)
        HDR (pid1, 24), UDPLOCATOR (127,0,0, 6, 1),
        HDR (pid,  24), TCPLOCATOR (127,0,0, 7, 1), // accept if TCP enabled (for list construction)
        HDR (pid1, 24), TCPLOCATOR (127,0,0, 8, 1),
        HDR (pid,  24), UNKLOCATOR,                 // ignore
        HDR (pid1, 24), UNKLOCATOR,
        HDR (pid,  24), UDPLOCATOR (127,0,0, 9, 1), // accept if UDP enabled (three is when it gets interesting)
        HDR (pid1, 24), UDPLOCATOR (127,0,0,10, 1),
        HDR (pid,  24), TCPLOCATOR (127,0,0,11, 1), // accept if TCP enabled (three is when it gets interesting)
        HDR (pid1, 24), TCPLOCATOR (127,0,0,12, 1),
        HDR(DDSI_PID_SENTINEL, 0)
      };
      const ddsi_plist_src_t src = {
        .protocol_version = gv.config.protocol_version,
        .vendorid = DDSI_VENDORID_ECLIPSE,
        .encoding = DDSI_RTPS_PL_CDR_BE,
        .buf = plist_ok,
        .bufsz = sizeof (plist_ok),
        .strict = false
      };
      char *nextafter = NULL;
      ddsi_plist_t plist;
      dds_return_t rc = ddsi_plist_init_frommsg (&plist, &nextafter, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
      CU_ASSERT_EQ (rc, 0);
      CU_ASSERT_EQ ((const unsigned char *) nextafter, plist_ok + sizeof (plist_ok));
      if (factories == 0)
      {
        // nothing enabled, nothing present
        CU_ASSERT_EQ (plist.present, 0);
      }
      else
      {
        // should have both lists present
        CU_ASSERT_NEQ (plist.present & pids[pididx].pp_flag, 0);
        CU_ASSERT_NEQ (plist.present & pids[pid1idx].pp_flag, 0);
        const struct ddsi_locators *lpid = (const struct ddsi_locators *) ((const char *) &plist + pids[pididx].pp_offset);
        const struct ddsi_locators *lpid1 = (const struct ddsi_locators *) ((const char *) &plist + pids[pid1idx].pp_offset);
        const struct ddsi_locators_one *l = lpid->first;
        const struct ddsi_locators_one *l1 = lpid1->first;
        for (size_t pi = 0; pi < sizeof (plist_ok) - 4; pi += 28)
        {
          uint16_t pi_pid;
          uint32_t pi_kind, pi_port;
          memcpy (&pi_pid, plist_ok + pi, sizeof (pi_pid));
          memcpy (&pi_kind, plist_ok + pi + 4, sizeof (pi_kind));
          memcpy (&pi_port, plist_ok + pi + 8, sizeof (pi_port));
          pi_pid = ddsrt_fromBE2u (pi_pid);
          pi_kind = ddsrt_fromBE4u (pi_kind);
          pi_port = ddsrt_fromBE4u (pi_port);

          if (pi_kind == UNKNOWN_KIND || !(factories & pi_kind))
            ; // skip ignored ones
          else
          {
            const struct ddsi_locators_one *lcmp;
            if (pi_pid == pid) {
              lcmp = l; l = l->next;
            } else {
              lcmp = l1; l1 = l1->next;
            }
            CU_ASSERT_NEQ_FATAL (lcmp, NULL);
            CU_ASSERT_EQ ((uint32_t) lcmp->loc.kind, pi_kind);
            CU_ASSERT_EQ (lcmp->loc.port, pi_port);
            CU_ASSERT_MEMEQ (lcmp->loc.address, sizeof (lcmp->loc.address), plist_ok + pi + 12, sizeof (lcmp->loc.address));
          }
        }
        CU_ASSERT_EQ (l, NULL);
        CU_ASSERT_EQ (l1, NULL);
      }
      ddsi_plist_fini (&plist);
    }
    teardown (&gv);
  }
}

static void check_data_representation_dedup (struct ddsi_domaingv *gv, const unsigned char *buf, size_t bufsz, uint32_t expected_n, const dds_data_representation_id_t *expected_ids)
{
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 5 },
    .vendorid = DDSI_VENDORID_ECLIPSE,
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = buf,
    .bufsz = bufsz,
    .strict = false
  };
  ddsi_plist_t plist;
  char *nextafter = NULL;
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, &nextafter, ~(uint64_t)0, ~(uint64_t)0, &src, gv, DDSI_PLIST_CONTEXT_ENDPOINT);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT_NEQ_FATAL (plist.qos.present & DDSI_QP_DATA_REPRESENTATION, 0);
  CU_ASSERT_EQ_FATAL (plist.qos.data_representation.value.n, expected_n);
  CU_ASSERT_NEQ_FATAL (plist.qos.data_representation.value.ids, NULL);
  for (uint32_t i = 0; i < expected_n; i++)
    CU_ASSERT_EQ (plist.qos.data_representation.value.ids[i], expected_ids[i]);
  ddsi_plist_fini (&plist);
}

CU_Test (ddsi_plist, data_representation_dedup, .init = ddsi_plist_init_tables)
{
  struct ddsi_domaingv gv;
  setup (&gv, 0);

  /* Small list (<= 8 elements, linear scan path) */
  {
    const unsigned char data[] = {
      HDR (DDSI_PID_DATA_REPRESENTATION, 16),
      0, 0, 0, 5,
      0, 0,  0, 0,  0, 2,  0, 0,  0, 1,  0, 0,
      HDR (DDSI_PID_SENTINEL, 0)
    };
    const dds_data_representation_id_t expected[] = {
      DDS_DATA_REPRESENTATION_XCDR1,
      DDS_DATA_REPRESENTATION_XCDR2,
      DDS_DATA_REPRESENTATION_XML
    };
    check_data_representation_dedup (&gv, data, sizeof (data), 3, expected);
  }

  /* Larger list (> 8 elements, bitset path) with duplicates and negative/boundary int16 values */
  {
    const unsigned char data[] = {
      HDR (DDSI_PID_DATA_REPRESENTATION, 32),
      0, 0, 0, 14,
      0x00, 0x00,  0xff, 0xff,  0x80, 0x00,  0x7f, 0xff,
      0x00, 0x02,  0x00, 0x00,  0xff, 0xff,  0x00, 0x01,
      0x80, 0x00,  0x7f, 0xff,  0x00, 0x64,  0x00, 0x02,
      0x00, 0x64,  0xff, 0xfe,
      HDR (DDSI_PID_SENTINEL, 0)
    };
    const dds_data_representation_id_t expected[] = {
      DDS_DATA_REPRESENTATION_XCDR1, -1, INT16_MIN, INT16_MAX,
      DDS_DATA_REPRESENTATION_XCDR2, DDS_DATA_REPRESENTATION_XML, 100, -2
    };
    check_data_representation_dedup (&gv, data, sizeof (data), 8, expected);
  }

  /* Bitset path with no duplicates (no realloc shrink) */
  {
    const unsigned char data[] = {
      HDR (DDSI_PID_DATA_REPRESENTATION, 24),
      0, 0, 0, 10,
      0x00, 0x00,  0x00, 0x01,  0x00, 0x02,  0xff, 0xff,  0xff, 0xfe,
      0x00, 0x0a,  0x00, 0x14,  0x00, 0x1e,  0x80, 0x00,  0x7f, 0xff,
      HDR (DDSI_PID_SENTINEL, 0)
    };
    const dds_data_representation_id_t expected[] = {
      0, 1, 2, -1, -2, 10, 20, 30, INT16_MIN, INT16_MAX
    };
    check_data_representation_dedup (&gv, data, sizeof (data), 10, expected);
  }

  /* Large list (10000 elements, 5000 distinct signed values) to exercise linear-time bitset scaling */
  {
    enum { CNT = 10000, DISTINCT = 5000, PARAM_LEN = 4 + CNT * 2 };
    const size_t bufsz = 4 + PARAM_LEN + 4;
    unsigned char *buf = ddsrt_malloc (bufsz);
    dds_data_representation_id_t *expected = ddsrt_malloc (DISTINCT * sizeof (*expected));

    const unsigned char hdr[] = { HDR (DDSI_PID_DATA_REPRESENTATION, PARAM_LEN) };
    memcpy (buf, hdr, 4);
    buf[4] = (unsigned char) ((CNT >> 24) & 0xff);
    buf[5] = (unsigned char) ((CNT >> 16) & 0xff);
    buf[6] = (unsigned char) ((CNT >> 8) & 0xff);
    buf[7] = (unsigned char) (CNT & 0xff);
    for (uint32_t i = 0; i < CNT; i++)
    {
      const int16_t val = (int16_t) ((int32_t) (i % DISTINCT) - 2500);
      const uint16_t uval = (uint16_t) val;
      buf[8 + i * 2] = (unsigned char) ((uval >> 8) & 0xff);
      buf[8 + i * 2 + 1] = (unsigned char) (uval & 0xff);
      if (i < DISTINCT)
        expected[i] = val;
    }
    const unsigned char sentinel[] = { HDR (DDSI_PID_SENTINEL, 0) };
    memcpy (buf + 4 + PARAM_LEN, sentinel, 4);

    check_data_representation_dedup (&gv, buf, bufsz, DISTINCT, expected);

    ddsrt_free (expected);
    ddsrt_free (buf);
  }

  teardown (&gv);
}

static void check_cyclone_version_info (int encoding, const unsigned char *data, size_t size, const ddsi_cyclone_version_info_t *exp)
{
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 5 },
    .vendorid = DDSI_VENDORID_ECLIPSE,
    .encoding = encoding,
    .buf = data,
    .bufsz = size,
    .strict = false
  };
  struct ddsi_domaingv gv;
  setup (&gv, 0);
  ddsi_plist_t plist;
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT_FATAL (plist.present & PP_CYCLONE_VERSION_INFO);
  const ddsi_cyclone_version_info_t *vi = &plist.cyclone_version_info;
  CU_ASSERT_EQ (vi->major, exp->major);
  CU_ASSERT_EQ (vi->minor, exp->minor);
  CU_ASSERT_EQ (vi->patch, exp->patch);
  CU_ASSERT_EQ (vi->revision, exp->revision);
  CU_ASSERT_EQ (vi->flags, exp->flags);
  CU_ASSERT_EQ (memcmp (vi->commit, exp->commit, sizeof (vi->commit)), 0);
  CU_ASSERT_STREQ (vi->internals, exp->internals);
  ddsi_plist_fini (&plist);
  teardown (&gv);
}

// The version numbers and commit are octets, so they are the same in either
// byte order; the flags are a uint32_t
CU_Test (ddsi_plist, cyclone_version_info_wire_format, .init = ddsi_plist_init_tables)
{
  const ddsi_cyclone_version_info_t exp = {
    .major = 11, .minor = 2, .patch = 3, .revision = 0, .flags = 0x40,
    .commit = { 0xb1, 0x60, 0x40, 0xf0, 0x33, 0xe3, 0xce, 0x8d, 0xcf, 0xd7, 0xcd, 0x7c },
    .internals = "a/b"
  };
  const unsigned char data_be[] = {
    HDR (DDSI_PID_CYCLONE_VERSION_INFO, 28),
    11, 2, 3, 0, SER32BE (0x40),
    0xb1, 0x60, 0x40, 0xf0, 0x33, 0xe3, 0xce, 0x8d, 0xcf, 0xd7, 0xcd, 0x7c,
    SER32BE (4), 'a', '/', 'b', 0,
    HDR (DDSI_PID_SENTINEL, 0)
  };
  check_cyclone_version_info (DDSI_RTPS_PL_CDR_BE, data_be, sizeof (data_be), &exp);
  const unsigned char data_le[] = {
    0x07, 0x80, 28, 0,
    11, 2, 3, 0, 0x40, 0, 0, 0,
    0xb1, 0x60, 0x40, 0xf0, 0x33, 0xe3, 0xce, 0x8d, 0xcf, 0xd7, 0xcd, 0x7c,
    4, 0, 0, 0, 'a', '/', 'b', 0,
    0x01, 0x00, 0, 0
  };
  check_cyclone_version_info (DDSI_RTPS_PL_CDR_LE, data_le, sizeof (data_le), &exp);
}

// Older versions send a uint32_t version and uint32_t[3] unused, all 0: that
// must decode as an unknown version and commit
CU_Test (ddsi_plist, cyclone_version_info_old_format, .init = ddsi_plist_init_tables)
{
  const ddsi_cyclone_version_info_t exp = {
    .flags = 0x40, .internals = "host/11.1.0/Linux/Linux"
  };
  const unsigned char data[] = {
    HDR (DDSI_PID_CYCLONE_VERSION_INFO, 48),
    SER32BE (0), SER32BE (0x40), SER32BE (0), SER32BE (0), SER32BE (0),
    SER32BE (24), 'h','o','s','t','/','1','1','.','1','.','0','/','L','i','n','u','x','/','L','i','n','u','x',0,
    HDR (DDSI_PID_SENTINEL, 0)
  };
  check_cyclone_version_info (DDSI_RTPS_PL_CDR_BE, data, sizeof (data), &exp);
}

// OpenSplice uses the same parameter id with its own vendor id; Cyclone no
// longer interprets it, so it must be ignored
CU_Test (ddsi_plist, cyclone_version_info_ignored_from_opensplice, .init = ddsi_plist_init_tables)
{
  const unsigned char data[] = {
    HDR (DDSI_PID_CYCLONE_VERSION_INFO, 28),
    SER32BE (0), SER32BE (0x40), SER32BE (0), SER32BE (0), SER32BE (0),
    SER32BE (4), 'a','/','b',0,
    HDR (DDSI_PID_SENTINEL, 0)
  };
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 1 },
    .vendorid = DDSI_VENDORID (ADLINK_OSPL),
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = data,
    .bufsz = sizeof (data),
    .strict = false
  };
  struct ddsi_domaingv gv;
  setup (&gv, 0);
  ddsi_plist_t plist;
  const dds_return_t rc = ddsi_plist_init_frommsg (&plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, &gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  CU_ASSERT (!(plist.present & PP_CYCLONE_VERSION_INFO));
  ddsi_plist_fini (&plist);
  teardown (&gv);
}

CU_Test (ddsi_plist, cyclone_version_info_set_version)
{
  ddsi_cyclone_version_info_t vi;
  memset (&vi, 0xff, sizeof (vi));
  ddsi_cyclone_version_info_set_version (&vi, 11, 2, 300, "b16040f033e3ce8dcfd7cd7c553b6015452e6301");
  CU_ASSERT_EQ (vi.major, 11);
  CU_ASSERT_EQ (vi.minor, 2);
  CU_ASSERT_EQ (vi.patch, 255);
  CU_ASSERT_EQ (vi.revision, 0);
  const uint8_t commit[] = { 0xb1, 0x60, 0x40, 0xf0, 0x33, 0xe3, 0xce, 0x8d, 0xcf, 0xd7, 0xcd, 0x7c };
  CU_ASSERT_EQ (memcmp (vi.commit, commit, sizeof (commit)), 0);

  // "unknown" (no git), a hash that is too short and one with an invalid
  // character all leave the commit as all-zero
  static const char *invalid[] = { "unknown", "", "b16040f0", "b16040f033e3ce8dcfd7cd7X553b6015452e6301" };
  const uint8_t zero[DDSI_CYCLONE_VERSION_INFO_COMMIT_SIZE] = { 0 };
  for (size_t i = 0; i < sizeof (invalid) / sizeof (invalid[0]); i++)
  {
    memset (&vi, 0xff, sizeof (vi));
    ddsi_cyclone_version_info_set_version (&vi, 1, 2, 3, invalid[i]);
    CU_ASSERT_EQ (memcmp (vi.commit, zero, sizeof (zero)), 0);
  }
}

static void decode_participant_plist (ddsi_plist_t *plist, struct ddsi_domaingv *gv, ddsi_vendorid_t vendor, const unsigned char *data, size_t size)
{
  const ddsi_plist_src_t src = {
    .protocol_version = { 2, 1 },
    .vendorid = vendor,
    .encoding = DDSI_RTPS_PL_CDR_BE,
    .buf = data,
    .bufsz = size,
    .strict = false
  };
  const dds_return_t rc = ddsi_plist_init_frommsg (plist, NULL, ~(uint64_t)0, ~(uint64_t)0, &src, gv, DDSI_PLIST_CONTEXT_PARTICIPANT);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
}

// RTI and eProsima send a 4-octet product version in 0x8000, any other vendor
// is ignored
CU_Test (ddsi_plist, product_version, .init = ddsi_plist_init_tables)
{
  const unsigned char data[] = {
    HDR (DDSI_PID_PRODUCT_VERSION, 4), 7, 3, 0, 1,
    HDR (DDSI_PID_SENTINEL, 0)
  };
  static const struct { ddsi_vendorid_t vendor; bool present; const char *version; } cases[] = {
    { DDSI_VENDORID (RTI), true, "7.3.0.1" },
    { DDSI_VENDORID (RTI_MICRO), true, "7.3.0.1" },
    { DDSI_VENDORID (EPROSIMA), true, "7.3.0.1" },
    { DDSI_VENDORID (ECLIPSE), false, "" },
    { DDSI_VENDORID (ADLINK_OSPL), false, "" },
    { DDSI_VENDORID (OCI), false, "" }
  };
  struct ddsi_domaingv gv;
  setup (&gv, 0);
  for (size_t i = 0; i < sizeof (cases) / sizeof (cases[0]); i++)
  {
    ddsi_plist_t plist;
    decode_participant_plist (&plist, &gv, cases[i].vendor, data, sizeof (data));
    CU_ASSERT_EQ (!!(plist.present & PP_PRODUCT_VERSION), cases[i].present);
    if (cases[i].present)
    {
      CU_ASSERT_EQ (plist.product_version.major, 7);
      CU_ASSERT_EQ (plist.product_version.minor, 3);
      CU_ASSERT_EQ (plist.product_version.patch, 0);
      CU_ASSERT_EQ (plist.product_version.revision, 1);
    }
    char buf[64];
    ddsi_plist_version_string (buf, sizeof (buf), cases[i].vendor, &plist);
    CU_ASSERT_STREQ (buf, cases[i].version);
    ddsi_plist_fini (&plist);
  }
  teardown (&gv);
}

CU_Test (ddsi_plist, version_string)
{
  ddsi_plist_t plist;
  char buf[64];

  // Cyclone with version and commit, revision only if non-zero
  ddsi_plist_init_empty (&plist);
  plist.present = PP_CYCLONE_VERSION_INFO;
  ddsi_cyclone_version_info_set_version (&plist.cyclone_version_info, 11, 2, 0, "b16040f033e3ce8dcfd7cd7c553b6015452e6301");
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "11.2.0+b16040f033e3ce8dcfd7cd7c");
  plist.cyclone_version_info.revision = 4;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "11.2.0.4+b16040f033e3ce8dcfd7cd7c");

  // without a commit
  ddsi_cyclone_version_info_set_version (&plist.cyclone_version_info, 11, 2, 0, "unknown");
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "11.2.0");

  // a buffer that is too small truncates
  ddsi_cyclone_version_info_set_version (&plist.cyclone_version_info, 11, 2, 0, "b16040f033e3ce8dcfd7cd7c553b6015452e6301");
  ddsi_plist_version_string (buf, 10, DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "11.2.0+b1");

  // older versions: all-zero version, take it from the text
  memset (&plist.cyclone_version_info, 0, sizeof (plist.cyclone_version_info));
  char internals[] = "host/0.10.5/Linux/Linux";
  plist.cyclone_version_info.internals = internals;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "0.10.5");
  char internals_short[] = "host/0.10.5";
  plist.cyclone_version_info.internals = internals_short;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "0.10.5");
  char internals_none[] = "host";
  plist.cyclone_version_info.internals = internals_none;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "");
  plist.cyclone_version_info.internals = NULL;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "");

  // Cyclone version info only counts for Cyclone
  ddsi_cyclone_version_info_set_version (&plist.cyclone_version_info, 11, 2, 0, "unknown");
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (RTI), &plist);
  CU_ASSERT_STREQ (buf, "");

  // nothing known
  plist.present = 0;
  ddsi_plist_version_string (buf, sizeof (buf), DDSI_VENDORID (ECLIPSE), &plist);
  CU_ASSERT_STREQ (buf, "");
}
