// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include "dds/dds.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/avl.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_endpoint.h"
#include "dds/ddsi/ddsi_thread.h"
#include "ddsi__endpoint_match.h"
#include "dds__entity.h"
#include "test_common.h"

static dds_entity_t create_domain_with_hb_ack_latency (dds_domainid_t domainid)
{
  const char *config_base =
    "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}"
    "<Internal>"
    "  <MeasureHbToAckLatency>true</MeasureHbToAckLatency>"
    "</Internal>"
    "<Discovery>"
    "  <ExternalDomainId>0</ExternalDomainId>"
    "  <Tag>${CYCLONEDDS_PID}</Tag>"
    "</Discovery>";
  char *config = ddsrt_expand_envvars (config_base, domainid);
  const dds_entity_t dom = dds_create_domain (domainid, config);
  CU_ASSERT_GT_FATAL (dom, 0);
  ddsrt_free (config);
  return dom;
}

static bool writer_has_hb_ack_latency (dds_entity_t writer)
{
  struct dds_entity *x;
  bool found = false;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (writer, &x), 0);
  struct ddsi_domaingv *gv = &x->m_domain->gv;
  ddsi_thread_state_awake (ddsi_lookup_thread_state (), gv);
  struct ddsi_writer *wr = ddsi_entidx_lookup_writer_guid (gv->entity_index, &x->m_guid);
  CU_ASSERT_NEQ_FATAL (wr, NULL);
  ddsrt_mutex_lock (&wr->e.lock);
  ddsrt_avl_iter_t it;
  for (struct ddsi_wr_prd_match *m = ddsrt_avl_iter_first (&ddsi_wr_readers_treedef, &wr->readers, &it); m && !found; m = ddsrt_avl_iter_next (&it))
  {
    for (int i = 0; i < DDSI_LAT_ESTIM_MEDIAN_WINSZ; i++)
      if (m->hb_to_ack_latency.window[i] > 0.0f)
        found = true;
  }
  ddsrt_mutex_unlock (&wr->e.lock);
  ddsi_thread_state_asleep (ddsi_lookup_thread_state ());
  dds_entity_unpin (x);
  return found;
}

// With MeasureHbToAckLatency enabled, the reader must return the timestamp
// of the heartbeat in its AckNack, so that the writer can compute the
// heartbeat-to-ack latency
CU_Test (ddsc_hb_ack_latency, measured)
{
  char topic_name[100];
  create_unique_topic_name ("ddsc_hb_ack_latency", topic_name, sizeof (topic_name));

  const dds_entity_t dom0 = create_domain_with_hb_ack_latency (0);
  const dds_entity_t dom1 = create_domain_with_hb_ack_latency (1);
  const dds_entity_t pp0 = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp0, 0);
  const dds_entity_t pp1 = dds_create_participant (1, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp1, 0);

  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_INFINITY);
  dds_qset_history (qos, DDS_HISTORY_KEEP_ALL, 0);
  const dds_entity_t tp0 = dds_create_topic (pp0, &Space_Type1_desc, topic_name, qos, NULL);
  CU_ASSERT_GT_FATAL (tp0, 0);
  const dds_entity_t tp1 = dds_create_topic (pp1, &Space_Type1_desc, topic_name, qos, NULL);
  CU_ASSERT_GT_FATAL (tp1, 0);
  const dds_entity_t wr = dds_create_writer (pp0, tp0, qos, NULL);
  CU_ASSERT_GT_FATAL (wr, 0);
  const dds_entity_t rd = dds_create_reader (pp1, tp1, qos, NULL);
  CU_ASSERT_GT_FATAL (rd, 0);
  dds_delete_qos (qos);
  sync_reader_writer (pp1, rd, pp0, wr);

  bool measured = false;
  for (int32_t i = 0; i < 40 && !measured; i++)
  {
    dds_return_t rc = dds_write (wr, &(Space_Type1){ i, 0, 0 });
    CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
    rc = dds_wait_for_acks (wr, DDS_SECS (1));
    CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
    measured = writer_has_hb_ack_latency (wr);
    if (!measured)
      dds_sleepfor (DDS_MSECS (50));
  }
  CU_ASSERT (measured);

  dds_return_t rc = dds_delete (dom1);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
  rc = dds_delete (dom0);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);
}
