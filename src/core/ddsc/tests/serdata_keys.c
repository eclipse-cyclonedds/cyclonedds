// Copyright(c) 2023 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <assert.h>
#include <limits.h>

#include "dds/dds.h"
#include "dds/cdr/dds_cdrstream.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/md5.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsi/ddsi_protocol.h"
#include "dds__serdata_default.h"
#include "test_common.h"
#include "mem_ser.h"
#include "SerdataData.h"
#include "CdrStreamKeySize.h"

#define DDS_CONFIG "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}<Discovery><ExternalDomainId>0</ExternalDomainId></Discovery>"


static dds_entity_t create_pp (dds_domainid_t domain_id)
{
  char *conf = ddsrt_expand_envvars(DDS_CONFIG, domain_id);
  dds_entity_t domain = dds_create_domain (domain_id, conf);
  CU_ASSERT_GEQ_FATAL (domain, 0);
  dds_entity_t participant = dds_create_participant (domain_id, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant, 0);
  ddsrt_free (conf);
  return participant;
}

static void check_from_keyhash (const struct ddsi_serdata *ref, const unsigned char *keyholder, size_t size, bool direct)
{
  ddsi_keyhash_t hash = { .value = { 0 } };
  struct ddsi_serdata *decoded;
  if (!direct)
  {
    ddsi_serdata_get_keyhash (ref, &hash, true);
    CU_ASSERT_EQ_FATAL (ddsi_serdata_from_keyhash_err (&decoded, ref->type, &hash), DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT_EQ (decoded, NULL);
    return;
  }

  CU_ASSERT_LEQ_FATAL (size, sizeof (hash.value));
  memcpy (hash.value, keyholder, size);
  CU_ASSERT_EQ_FATAL (ddsi_serdata_from_keyhash_err (&decoded, ref->type, &hash), DDS_RETCODE_OK);
  CU_ASSERT_NEQ_FATAL (decoded, NULL);
  CU_ASSERT_EQ (decoded->kind, SDK_KEY);
  CU_ASSERT_EQ (decoded->hash, ref->hash);
  CU_ASSERT (ddsi_serdata_eqkey (decoded, ref));

  // The reconstructed key-only sample includes the topic's normal encapsulation and headers.
  const uint32_t wire_size = ddsi_serdata_size (ref);
  CU_ASSERT_EQ_FATAL (ddsi_serdata_size (decoded), wire_size);
  ddsrt_iovec_t expected, actual;
  struct ddsi_serdata *expected_ref = ddsi_serdata_to_ser_ref (ref, 0, wire_size, &expected);
  struct ddsi_serdata *actual_ref = ddsi_serdata_to_ser_ref (decoded, 0, wire_size, &actual);
  CU_ASSERT_MEMEQ (actual.iov_base, actual.iov_len, expected.iov_base, expected.iov_len);
  ddsi_serdata_to_ser_unref (actual_ref, &actual);
  ddsi_serdata_to_ser_unref (expected_ref, &expected);
  ddsi_serdata_unref (decoded);

  if (size < sizeof (hash.value))
  {
    hash.value[size] = 1;
    CU_ASSERT_EQ (ddsi_serdata_from_keyhash_err (&decoded, ref->type, &hash), DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT_EQ (decoded, NULL);
  }
}

static void do_test_key_write_xcdrv (const dds_topic_descriptor_t *desc, size_t sample_sz, dds_data_representation_id_t data_repr)
{
  dds_entity_t participant1 = create_pp (0);
  dds_entity_t participant2 = create_pp (1);

  dds_qos_t *qos = dds_create_qos ();
  dds_qset_data_representation (qos, 1, (dds_data_representation_id_t[]) { data_repr });
  dds_qset_history (qos, DDS_HISTORY_KEEP_ALL, 0);
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_SECS (10));

  char topic_name[100];
  create_unique_topic_name ("ddsc_serdata", topic_name, sizeof (topic_name));
  dds_entity_t topic1 = dds_create_topic (participant1, desc, topic_name, qos, NULL);
  dds_entity_t topic2 = dds_create_topic (participant2, desc, topic_name, qos, NULL);
  dds_delete_qos (qos);

  dds_entity_t rd = dds_create_reader (participant1, topic1, NULL, NULL);
  dds_entity_t wr1 = dds_create_writer (participant1, topic1, NULL, NULL);
  dds_entity_t wr2 = dds_create_writer (participant2, topic2, NULL, NULL);
  sync_reader_writer (participant1, rd, participant1, wr1);
  sync_reader_writer (participant1, rd, participant2, wr2);

  unsigned char * sample = dds_alloc (sample_sz);
  memset (sample, 1, sample_sz);
  dds_sample_info_t sample_info[2];
  dds_return_t ret;

  ret = dds_set_status_mask (rd, DDS_DATA_AVAILABLE_STATUS);
  CU_ASSERT_EQ_FATAL (ret, 0);
  dds_entity_t ws = dds_create_waitset (participant1);
  CU_ASSERT_GEQ_FATAL (ws, 0);
  ret = dds_waitset_attach (ws, rd, 0);
  CU_ASSERT_EQ_FATAL (ret, 0);

  // Write data (checks key-from-sample and key-from-data)
  dds_write (wr1, sample);
  dds_write (wr2, sample);

  void *samples[2];
  samples[0] = NULL;

  ret = dds_waitset_wait (ws, NULL, 0, DDS_INFINITY);
  CU_ASSERT_GEQ_FATAL (ret, 0);

  uint32_t n_data = 0;
  dds_instance_handle_t ih = 0;
  while (n_data < 2)
  {
    dds_return_t n = dds_take (rd, samples, sample_info, 2, 2);
    CU_ASSERT_GEQ_FATAL (n, 0);
    n_data += (uint32_t) n;
    for (int32_t m = 0; m < n; m++)
    {
      CU_ASSERT_NEQ_FATAL (sample_info[m].valid_data, 0);
      if (ih == 0)
        ih = sample_info[m].instance_handle;
      else
        CU_ASSERT_EQ_FATAL (ih, sample_info[m].instance_handle);
    }
    dds_return_loan (rd, samples, n);
    dds_sleepfor (DDS_MSECS (10));
  }

  // Dispose (checks key-from-sample and key-from-key)
  dds_dispose (wr1, sample);
  ret = dds_waitset_wait (ws, NULL, 0, DDS_INFINITY);
  CU_ASSERT_GEQ_FATAL (ret, 0);

  // take the dispose and store its instance handle
  samples[0] = NULL;
  ret = dds_take (rd, samples, sample_info, 1, 1);
  CU_ASSERT_EQ_FATAL (ret, 1);
  ih = sample_info[0].instance_handle;
  CU_ASSERT_FATAL (!sample_info[0].valid_data);
  dds_return_loan (rd, samples, ret);

  // write a sample to make the instance alive again
  dds_write (wr2, sample);
  ret = dds_waitset_wait (ws, NULL, 0, DDS_INFINITY);
  CU_ASSERT_GEQ_FATAL (ret, 0);
  samples[0] = NULL;
  ret = dds_take (rd, samples, sample_info, 1, 1);
  CU_ASSERT_EQ_FATAL (ret, 1);
  dds_return_loan (rd, samples, ret);

  // dispose from wr2 and take the dispose
  dds_dispose (wr2, sample);
  ret = dds_waitset_wait (ws, NULL, 0, DDS_INFINITY);
  CU_ASSERT_GEQ_FATAL (ret, 0);
  samples[0] = NULL;
  ret = dds_take (rd, samples, sample_info, 1, 1);
  CU_ASSERT_EQ_FATAL (ret, 1);
  CU_ASSERT_FATAL (!sample_info[0].valid_data);
  CU_ASSERT_EQ_FATAL (ih, sample_info[0].instance_handle);
  dds_return_loan (rd, samples, ret);

  // Cleanup
  dds_delete (DDS_CYCLONEDDS_HANDLE);
  dds_free (sample);
}

#define D(t, x) { &t ## _desc, sizeof (t), x }
CU_Test(ddsc_serdata, key_write_xcdrv)
{
  static dds_data_representation_id_t data_repr[2] = { DDS_DATA_REPRESENTATION_XCDR1, DDS_DATA_REPRESENTATION_XCDR2 };

  static const struct {
    const dds_topic_descriptor_t *desc;
    size_t sample_sz;
    bool use_xcdrv1;
  } tests[] = {
    D(SerdataKeyOrder, true),
    D(SerdataKeyOrderId, true),
    D(SerdataKeyOrderHashId, true),
    D(SerdataKeyOrderAppendable, false),
    D(SerdataKeyOrderMutable, false),
    D(CdrStreamKeySize_empty_key_final, true),
    D(CdrStreamKeySize_empty_key_appendable, true),
    D(CdrStreamKeySize_empty_key_mutable, true)
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
    for (uint32_t dr = 0; dr < sizeof (data_repr) / sizeof (data_repr[0]); dr++)
      if (tests[i].use_xcdrv1 || data_repr[dr] != DDS_DATA_REPRESENTATION_XCDR1)
        do_test_key_write_xcdrv (tests[i].desc, tests[i].sample_sz, data_repr[dr]);
}
#undef D

static void check_direct_keyhash (const dds_topic_descriptor_t *topic, const void *sample, void *decoded,
    const unsigned char expected[DDS_FIXED_KEY_MAX_SIZE], size_t key_size)
{
  const struct dds_cdrstream_allocator *allocator = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, topic), DDS_RETCODE_OK);
  dds_ostreamBE_t os;
  dds_ostreamBE_init (&os, allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, allocator, sample, &desc));
  CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, expected, key_size);
  CU_ASSERT (dds_stream_read_keyhash (expected, decoded, allocator, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE));
  dds_ostreamBE_fini (&os, allocator);
  dds_cdrstream_desc_fini (&desc, allocator);
}

static void check_empty_external_key (const dds_topic_descriptor_t *topic, void *sample,
    uint8_t *id, SerdataEmptyExternalKey **metadata, bool appendable)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, topic), DDS_RETCODE_OK);
  const unsigned char hash[DDS_FIXED_KEY_MAX_SIZE] = { id ? 73 : 0 };
  CU_ASSERT_FATAL (dds_stream_read_keyhash (hash, sample, a, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE));
  if (id)
    CU_ASSERT_EQ (*id, 73);
  CU_ASSERT_NEQ_FATAL (*metadata, NULL);
  CU_ASSERT_NEQ_FATAL ((*metadata)->leaf, NULL);
  CU_ASSERT_EQ ((*metadata)->leaf->payload, NULL);

  dds_ostream_t os;
  dds_ostream_init (&os, a, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT_FATAL (dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, sample, &desc));
  CU_ASSERT_EQ_FATAL (os.m_index, (appendable ? 4u : 0u) + (id ? 1u : 0u));
  if (appendable)
  {
    const uint32_t dheader = id ? 1u : 0u;
    CU_ASSERT_MEMEQ (os.m_buffer, 4, &dheader, 4);
  }
  if (id)
    CU_ASSERT_EQ (os.m_buffer[os.m_index - 1], 73);
  dds_sample_free (sample, topic, DDS_FREE_KEY);
  CU_ASSERT_EQ (*metadata, NULL);
  memset (sample, 0, topic->m_size);

  dds_istream_t is;
  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  dds_stream_read_key (&is, sample, a, &desc);
  CU_ASSERT_EQ (is.m_index, os.m_index);
  if (id)
    CU_ASSERT_EQ (*id, 73);
  CU_ASSERT_NEQ_FATAL (*metadata, NULL);
  CU_ASSERT_NEQ_FATAL ((*metadata)->leaf, NULL);
  CU_ASSERT_EQ ((*metadata)->leaf->payload, NULL);
  dds_sample_free (sample, topic, DDS_FREE_KEY);
  CU_ASSERT_EQ (*metadata, NULL);
  dds_ostream_fini (&os, a);
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test(ddsc_serdata, empty_external_key)
{
  SerdataEmptyExternalFinal f = { 0 };
  check_empty_external_key (&SerdataEmptyExternalFinal_desc, &f, &f.id, &f.metadata, false);
  SerdataEmptyExternalAppendable a = { 0 };
  check_empty_external_key (&SerdataEmptyExternalAppendable_desc, &a, &a.id, &a.metadata, true);
  SerdataOnlyEmptyExternal e = { 0 };
  check_empty_external_key (&SerdataOnlyEmptyExternal_desc, &e, NULL, &e.metadata, true);
}

static void copy_instance_key (const dds_topic_descriptor_t *desc, const void *src, void *dst)
{
  dds_entity_t pp = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp, 0);
  char name[100];
  create_unique_topic_name ("free_instance_key", name, sizeof (name));
  dds_entity_t topic = dds_create_topic (pp, desc, name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_entity_t wr = dds_create_writer (pp, topic, NULL, NULL);
  CU_ASSERT_GT_FATAL (wr, 0);
  dds_instance_handle_t ih;
  CU_ASSERT_EQ_FATAL (dds_register_instance (wr, &ih, src), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_instance_get_key (wr, ih, dst), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (pp), DDS_RETCODE_OK);
}

CU_Test(ddsc_serdata, free_instance_key)
{
  CU_ASSERT (SerdataKeyStringBounded_desc.m_flagset & DDS_TOPIC_KEY_NO_ALLOC);
  CU_ASSERT_EQ (SerdataEmptyExternalFinal_desc.m_flagset & DDS_TOPIC_KEY_NO_ALLOC, 0);
  CU_ASSERT_EQ (SerdataOnlyEmptyExternal_desc.m_flagset & DDS_TOPIC_KEY_NO_ALLOC, 0);

  int32_t payload = 42;
  SerdataEmptyExternalLeaf leaf = { .payload = &payload };
  SerdataEmptyExternalKey metadata = { .leaf = &leaf };
  SerdataEmptyExternalFinal src = { .id = 73, .metadata = &metadata }, dst = { 0 };
  copy_instance_key (&SerdataEmptyExternalFinal_desc, &src, &dst);
  CU_ASSERT_EQ (dst.id, src.id);
  CU_ASSERT_NEQ_FATAL (dst.metadata, NULL);
  CU_ASSERT_NEQ_FATAL (dst.metadata->leaf, NULL);
  SerdataEmptyExternalFinal_free (&dst, DDS_FREE_KEY);
  CU_ASSERT_EQ (dst.metadata, NULL);
  SerdataFreeKeyElement item = { .id = "key", .payload = "value" };
  SerdataFreeKey mutable_src = {
    .embedded = { item }, .items = { 1, 1, &item, false },
    .choice = { ._d = 1, ._u.label = "case" }, .note = "note"
  }, mutable_dst = { 0 };
  copy_instance_key (&SerdataFreeKey_desc, &mutable_src, &mutable_dst);
  CU_ASSERT_STREQ (mutable_dst.embedded[0].id, "key");
  CU_ASSERT_EQ_FATAL (mutable_dst.items._length, 1);
  CU_ASSERT_STREQ (mutable_dst.items._buffer[0].id, "key");
  CU_ASSERT_EQ (mutable_dst.note, NULL);
  CU_ASSERT_EQ (mutable_dst.embedded[0].payload, NULL);
  CU_ASSERT_EQ (mutable_dst.items._buffer[0].payload, NULL);
  SerdataFreeKey_free (&mutable_dst, DDS_FREE_KEY);
  CU_ASSERT_EQ (mutable_dst.embedded[0].id, NULL);
  CU_ASSERT_EQ (mutable_dst.items._buffer, NULL);
  SerdataFreeKey_free (&mutable_dst, DDS_FREE_CONTENTS);
}

CU_Test(ddsc_serdata, free_key_preserves_nonkeys)
{
  SerdataFreeKeyElement borrowed = { dds_string_dup ("id"), dds_string_dup ("borrowed") };
  SerdataFreeKey sample = {
    .embedded = {{ dds_string_dup ("id"), dds_string_dup ("embedded") }},
    .items = { ._maximum = 1, ._length = 1, ._buffer = &borrowed, ._release = false },
    .choice = { ._d = 1, ._u.label = dds_string_dup ("active case") },
    .note = dds_string_dup ("note")
  };

  SerdataFreeKey_free (&sample, DDS_FREE_KEY);
  CU_ASSERT_EQ (sample.embedded[0].id, NULL);
  CU_ASSERT_STREQ (sample.embedded[0].payload, "embedded");
  CU_ASSERT_EQ (sample.items._buffer, &borrowed);
  CU_ASSERT_EQ (borrowed.id, NULL);
  CU_ASSERT_STREQ (borrowed.payload, "borrowed");
  CU_ASSERT_STREQ (sample.choice._u.label, "active case");
  CU_ASSERT_STREQ (sample.note, "note");
  SerdataFreeKey_free (&sample, DDS_FREE_CONTENTS);
}

CU_Test(ddsc_serdata, keyhash_projection)
{
  static const struct {
    const dds_topic_descriptor_t *topic;
    bool needs_projection;
    bool has_layouts;
  } tests[] = {
    { &SerdataKeyOrder_desc, false, false },
    { &SerdataKeyCharDiscriminator_desc, false, false },
    { &SerdataKeyCharChoice_desc, false, false },
    { &SerdataKeyOrderedChoice_desc, false, false },
    { &SerdataKeyMutableChoice_desc, false, false },
    { &SerdataKeyMutableChoices_desc, true, false },
    { &SerdataKeyAggregateChoice_desc, true, true }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, tests[i].topic), DDS_RETCODE_OK);
    CU_ASSERT_EQ (desc.member_ids.keyhash_needs_projection != 0, tests[i].needs_projection);
    CU_ASSERT_EQ (desc.member_ids.has_keyholder_layouts != 0, tests[i].has_layouts);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }

  const SerdataKeyOrderedChoice ordered = {
    .u = { ._d = 's', ._u.fields = { .a = 1, .b = 2, .c = UINT64_C(0x1122334455667788) } }
  };
  const unsigned char ordered_key[DDS_FIXED_KEY_MAX_SIZE] = { 's',1,0,0,SER64BE(UINT64_C(0x1122334455667788)) };
  SerdataKeyOrderedChoice ordered_out = { 0 };
  check_direct_keyhash (&SerdataKeyOrderedChoice_desc, &ordered, &ordered_out, ordered_key, 12);
  CU_ASSERT_EQ (ordered_out.u._d, 's');
  CU_ASSERT_EQ (ordered_out.u._u.fields.a, ordered.u._u.fields.a);
  CU_ASSERT_EQ (ordered_out.u._u.fields.b, 0);
  CU_ASSERT_EQ (ordered_out.u._u.fields.c, ordered.u._u.fields.c);

  const SerdataKeyMutableChoices choices = {
    .choices = { { ._d = 'a', ._u.value = 'x' }, { ._d = 'a', ._u.value = 'y' } }
  };
  // The array's DHEADER remains. Each mutable union is represented by its discriminator and selected arm.
  const unsigned char choices_key[DDS_FIXED_KEY_MAX_SIZE] = { SER_DHEADERBE(4),'a','x','a','y' };
  SerdataKeyMutableChoices choices_out = { 0 };
  check_direct_keyhash (&SerdataKeyMutableChoices_desc, &choices, &choices_out, choices_key, 8);
  for (size_t i = 0; i < 2; i++)
  {
    CU_ASSERT_EQ (choices_out.choices[i]._d, choices.choices[i]._d);
    CU_ASSERT_EQ (choices_out.choices[i]._u.value, choices.choices[i]._u.value);
  }
}

CU_Test(ddsc_serdata, keyhash_shared_collection_and_union_layout)
{
  const SerdataKeySharedLayout sample = {
    .elements = { { 1, 2 } }, .choice = { ._d = 'v', ._u.fields = { 3, 4 } }, .tail = 5
  };
  // Both occurrences of the appendable struct contribute just their two key octets.
  const unsigned char key[DDS_FIXED_KEY_MAX_SIZE] = { SER_DHEADERBE(2), 1, 2, 'v', 3, 4, 0, 0, 0, SER32BE(5) };
  SerdataKeySharedLayout out = { 0 };
  check_direct_keyhash (&SerdataKeySharedLayout_desc, &sample, &out, key, sizeof (key));
  CU_ASSERT_MEMEQ (out.elements, sizeof (out.elements), sample.elements, sizeof (sample.elements));
  CU_ASSERT_EQ (out.choice._d, 'v');
  CU_ASSERT_EQ (out.choice._u.fields.x, 3);
  CU_ASSERT_EQ (out.choice._u.fields.y, 4);
  CU_ASSERT_EQ (out.tail, 5);
}

CU_Test(ddsc_serdata, keyhash_collection_member_order)
{
  const SerdataKeyElementArray sample = { .elements = { { 1, 2, 3 }, { 4, 5, 6 } } };
  const unsigned char canonical[16] = { SER_DHEADERBE(4), 3, 1, 6, 4 };
  SerdataKeyElementArray out = { 0 };
  check_direct_keyhash (&SerdataKeyElementArray_desc, &sample, &out, canonical, 8);
  CU_ASSERT_EQ (out.elements[0].first, 1);
  CU_ASSERT_EQ (out.elements[1].last, 6);

#ifdef DDS_HAS_TYPELIB
  const dds_entity_t pp = create_pp (0);
  const dds_entity_t tp = dds_create_topic (pp, &SerdataKeyElementArray_desc, "KeyCollectionOrder", NULL, NULL);
  CU_ASSERT_GT_FATAL (tp, 0);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_get_typeinfo (tp, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *generated;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, pp, type_info, 0, &generated), DDS_RETCODE_OK);
  out = (SerdataKeyElementArray) { 0 };
  check_direct_keyhash (generated, &sample, &out, canonical, 8);
  dds_delete_topic_descriptor (generated);
  dds_free_typeinfo (type_info);
  dds_delete (DDS_CYCLONEDDS_HANDLE);
#endif

  // A descriptor without element member IDs can still write its historical key.
  const struct dds_cdrstream_allocator *allocator = &dds_cdrstream_default_allocator;
  const dds_topic_descriptor_t *topic = &SerdataKeyElementArray_desc;
  struct dds_cdrstream_desc legacy;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_init (&legacy, allocator, topic->m_size, topic->m_align,
      topic->m_flagset, topic->m_ops, topic->m_keys, topic->m_nkeys), DDS_RETCODE_OK);
  const unsigned char definition_order[] = { SER_DHEADERBE(4), 1, 3, 4, 6 };
  dds_ostreamBE_t os;
  dds_ostreamBE_init (&os, allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, allocator, (const char *) &sample, &legacy));
  CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, definition_order, sizeof (definition_order));
  out = (SerdataKeyElementArray) { 0 };
  CU_ASSERT (!dds_stream_read_keyhash (canonical, &out, allocator, &legacy, DDS_STREAM_NORMALIZE_FLAG_NONE));
  dds_ostreamBE_fini (&os, allocator);
  dds_cdrstream_desc_fini (&legacy, allocator);
}

CU_Test(ddsc_serdata, keys_wstring_fixed_endian)
{
  // Native-endian XCDR1/2 data: the key-only sample starts after the non-key tag.
  static const union { uint32_t align; unsigned char data[18]; } input = {
    .data = { SER32(42), SER32(4), SER16(0xd83d), SER16(0xde80), SER32(2), SER16(0x03a9) }
  };
  static const unsigned char key_be[] = {
    SER32BE(4), SER16BE(0xd83d), SER16BE(0xde80), SER32BE(2), SER16BE(0x03a9)
  };
  // The KeyHash input follows member-ID order, so the bounded string comes first.
  static const unsigned char keyhash_be[] = {
    SER32BE(2), SER16BE(0x03a9), 0, 0, SER32BE(4), SER16BE(0xd83d), SER16BE(0xde80)
  };
  const enum dds_cdr_enc_version versions[] = { DDSI_RTPS_CDR_ENC_VERSION_1, DDSI_RTPS_CDR_ENC_VERSION_2 };
  const struct dds_cdrstream_allocator * const allocator = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &SerdataWideStringKeys_desc), DDS_RETCODE_OK);
  for (size_t i = 0; i < sizeof (versions) / sizeof (versions[0]); i++)
  {
    dds_ostreamBE_t os;
    dds_istream_t is;
    dds_ostreamBE_init (&os, allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    dds_istream_init_well_formed (&is, sizeof (input.data), input.data, versions[i]);
    CU_ASSERT (dds_stream_extract_keyBE_from_data (&is, &os, allocator, &desc));
    CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, key_be, sizeof (key_be));

    os.x.m_index = 0;
    dds_istream_init_well_formed (&is, sizeof (input.data) - 4, input.data + 4, versions[i]);
    dds_stream_extract_keyBE_from_key (&is, &os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, allocator, &desc);
    CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, key_be, sizeof (key_be));

    os.x.m_index = 0;
    is.m_index = 0;
    dds_stream_extract_keyBE_from_key (&is, &os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, allocator, &desc);
    CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, keyhash_be, sizeof (keyhash_be));
    dds_ostreamBE_fini (&os, allocator);
  }
  dds_cdrstream_desc_fini (&desc, allocator);
}

#define T_INIT_SIMPLE(t) static void *init_ ## t (void) { \
  t *sample = ddsrt_malloc (sizeof (*sample)); \
  memset (sample, 0, sizeof (*sample)); \
  sample->a = 1; \
  sample->b = 2; \
  sample->c = 3; \
  return sample; \
}

T_INIT_SIMPLE(SerdataKeyOrder)
T_INIT_SIMPLE(SerdataKeyOrderId)
T_INIT_SIMPLE(SerdataKeyOrderHashId)
T_INIT_SIMPLE(SerdataKeyOrderAppendable)
T_INIT_SIMPLE(SerdataKeyOrderMutable)

static void *init_SerdataKeyCharChoice (void)
{
  SerdataKeyCharChoice *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (SerdataKeyCharChoice) {
    .ordinary = { ._d = 'a', ._u.value = 'x' }, .u = { ._d = 'a', ._u.value = 'b' }
  };
  return sample;
}

static void *init_SerdataKeyCharChoiceNoCase (void)
{
  SerdataKeyCharChoice *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (SerdataKeyCharChoice) { .ordinary = { ._d = 'a', ._u.value = 'x' }, .u._d = 'n' };
  return sample;
}

static void *init_SerdataKeyCharDiscriminator (void)
{
  SerdataKeyCharDiscriminator *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (SerdataKeyCharDiscriminator) { .u = { ._d = 'a', ._u.value = 'b' } };
  return sample;
}

static void *init_SerdataKeyAggregateChoice (void)
{
  SerdataKeyAggregateChoice *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (SerdataKeyAggregateChoice) { .u = { ._d = 's', ._u.fields = { .a = 1, .b = 2, .c = 3 } } };
  return sample;
}

static void *init_SerdataKeyAggregateChoiceSequence (void)
{
  static SerdataUnionElement items[] = { { 1, 2, 3 }, { 4, 5, 6 } };
  SerdataKeyAggregateChoice *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (SerdataKeyAggregateChoice) {
    .u = { ._d = 'q', ._u.items = { ._maximum = 2, ._length = 2, ._buffer = items } }
  };
  return sample;
}

static void *init_SerdataKeyExternal (void)
{
  SerdataKeyExternal *sample = ddsrt_malloc (sizeof (*sample));
  sample->fields = ddsrt_malloc (sizeof (*sample->fields));
  *sample->fields = (SerdataExternalFields) { .tag = 2, .item = { ._d = UINT64_C(0x100000001), ._u.number = 3 } };
  return sample;
}

#define T_INIT_NESTED(t) static void *init_ ## t (void) { \
  t *sample = ddsrt_malloc (sizeof (*sample)); \
  memset (sample, 0, sizeof (*sample)); \
  sample->x = 10; \
  sample->y = 20; \
  sample->z.a = 1; \
  sample->z.b = 2; \
  sample->z.c = 3; \
  return sample; \
}

T_INIT_NESTED(SerdataKeyOrderFinalNestedMutable)
T_INIT_NESTED(SerdataKeyOrderFinalNestedNonKeyMutable)
T_INIT_NESTED(SerdataKeyOrderAppendableNestedMutable)
T_INIT_NESTED(SerdataKeyOrderMutableNestedMutable)
T_INIT_NESTED(SerdataKeyOrderMutableNestedAppendable)
T_INIT_NESTED(SerdataKeyOrderMutableNestedFinal)

static void *init_SerdataKeyOrderFinalNestedNonKeyAppendable (void)
{
  SerdataKeyOrderFinalNestedNonKeyAppendable *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->x = 10;
  sample->y = 20;
  sample->z = ddsrt_malloc (sizeof (*sample->z));
  memset (sample->z, 0, sizeof (*sample->z));
  sample->z->a = 1;
  sample->z->b = 2;
  sample->z->c = 3;
  return sample;
}

static void *init_CdrStreamKeySize_t11 (void)
{
  CdrStreamKeySize_t11 *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (CdrStreamKeySize_t11) { .a = "abc", .b = 3 };
  return sample;
}

static void *init_CdrStreamKeySize_t32 (void)
{
  static uint8_t bytes[] = { 0x34, 0x56 };
  CdrStreamKeySize_t32 *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (CdrStreamKeySize_t32) { .a = 0x12, .b = { ._length = 2, ._maximum = 2, ._buffer = bytes } };
  return sample;
}

static void *init_CdrStreamKeySize_empty_key_final (void)
{
  return ddsrt_calloc (1, sizeof (CdrStreamKeySize_empty_key_final));
}

static void *init_CdrStreamKeySize_empty_key_appendable (void)
{
  return ddsrt_calloc (1, sizeof (CdrStreamKeySize_empty_key_appendable));
}

static void *init_CdrStreamKeySize_empty_key_mutable (void)
{
  return ddsrt_calloc (1, sizeof (CdrStreamKeySize_empty_key_mutable));
}

static void *init_CdrStreamKeySize_empty_key_array (void)
{
  return ddsrt_calloc (1, sizeof (CdrStreamKeySize_empty_key_array));
}

static void *init_CdrStreamKeySize_empty_key_bseq (void)
{
  static CdrStreamKeySize_empty_key_element elements[] = { { .payload = 5 }, { .payload = 7 } };
  CdrStreamKeySize_empty_key_bseq *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (CdrStreamKeySize_empty_key_bseq) { .elements = { ._length = 2, ._maximum = 2, ._buffer = elements } };
  return sample;
}

static void *init_CdrStreamKeySize_t47 (void)
{
  CdrStreamKeySize_t47 *sample = ddsrt_malloc (sizeof (*sample));
  *sample = (CdrStreamKeySize_t47) { ._d = 2, ._u.u2 = 7 };
  return sample;
}

static void *init_SerdataKeyString (void)
{
  SerdataKeyString *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = 1;
  sample->b = ddsrt_strdup ("test");
  return sample;
}

static void *init_SerdataKeyStringBounded (void)
{
  SerdataKeyStringBounded *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = 1;
  ddsrt_strlcpy (sample->b, "ts", 4);
  return sample;
}

static void *init_SerdataKeyStringAppendable (void)
{
  SerdataKeyStringAppendable *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = 1;
  sample->b = ddsrt_strdup ("test");
  return sample;
}

static void *init_SerdataKeyStringBoundedAppendable (void)
{
  SerdataKeyStringBoundedAppendable *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = 1;
  ddsrt_strlcpy (sample->b, "tst", 4);
  return sample;
}

static void *init_SerdataKeyArr (void)
{
  SerdataKeyArr *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  for (uint32_t n = 0; n < 12; n++)
    sample->a[n] = (uint8_t) n;
  return sample;
}

static void *init_SerdataKeyArrStrBounded (void)
{
  SerdataKeyArrStrBounded *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  for (uint32_t n = 0; n < 2; n++)
    ddsrt_strlcpy (sample->a[n], "ts", 3);
  return sample;
}

static void *init_SerdataKeySequence (void)
{
  SerdataKeySequence *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->s._length = sample->s._maximum = 2;
  sample->s._release = true;
  sample->s._buffer = ddsrt_malloc (2 * sizeof (*sample->s._buffer));
  memset (sample->s._buffer, 0, 2 * sizeof (*sample->s._buffer));
  sample->s._buffer[0] = 5;
  sample->s._buffer[1] = 6;
  return sample;
}

static void *init_SerdataKeySequenceStruct (void)
{
  SerdataKeySequenceStruct *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->s._length = sample->s._maximum = 2;
  sample->s._release = true;
  sample->s._buffer = ddsrt_malloc (2 * sizeof (*sample->s._buffer));
  memset (sample->s._buffer, 0, 2 * sizeof (*sample->s._buffer));
  sample->s._buffer[0].a = 5;
  sample->s._buffer[0].b = 6;
  sample->s._buffer[1].a = 7;
  sample->s._buffer[1].b = 8;
  return sample;
}

static void *init_SerdataKeySequenceStructAppendable (void)
{
  SerdataKeySequenceStructAppendable *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->s._length = sample->s._maximum = 2;
  sample->s._release = true;
  sample->s._buffer = ddsrt_malloc (2 * sizeof (*sample->s._buffer));
  memset (sample->s._buffer, 0, 2 * sizeof (*sample->s._buffer));
  sample->s._buffer[0].a = 5;
  sample->s._buffer[0].b = 6;
  sample->s._buffer[1].a = 7;
  sample->s._buffer[1].b = 8;
  return sample;
}

static void *init_SerdataKeySequenceNested (void)
{
  SerdataKeySequenceNested *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->s._length = sample->s._maximum = 2;
  sample->s._release = true;
  sample->s._buffer = ddsrt_malloc (2 * sizeof (*sample->s._buffer));
  memset (sample->s._buffer, 0, 2 * sizeof (*sample->s._buffer));

  for (int32_t i = 0; i < (int32_t) sample->s._length; i++) {
    sample->s._buffer[i]._length = sample->s._buffer[i]._maximum = 2;
    sample->s._buffer[i]._release = true;
    sample->s._buffer[i]._buffer = ddsrt_malloc (2 * sizeof (*sample->s._buffer[i]._buffer));
    memset (sample->s._buffer[i]._buffer, 0, 2 * sizeof (*sample->s._buffer[i]._buffer));
    sample->s._buffer[i]._buffer[0] = (enum en_seq) (2 * i);
    sample->s._buffer[i]._buffer[1] = (enum en_seq) (2 * i + 1);
  }

  return sample;
}

static void *init_SerdataKeyNestedFinalImplicit (void)
{
  SerdataKeyNestedFinalImplicit *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->d = (SerdataKeyNestedFinalImplicitSubtype) { .x = 1, .y = 2, .z = { .a = 3, .b = 4, .c = 5 } };
  sample->e = (SerdataKeyNestedFinalImplicitSubtype) { .x = 11, .y = 12, .z = { .a = 13, .b = 14, .c = 15 } };
  sample->f = 20;
  return sample;
}

static void *init_SerdataKeyNestedFinalImplicit2 (void)
{
  SerdataKeyNestedFinalImplicit2 *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = (SerdataKeyNestedFinalImplicit2Subtype1) { .c = { .e = { .x = 1, .y = 2 }, .f = { .x = 3, .y = 4 } }, .d = { .e = { .x = 5, .y = 6 }, .f = { .x = 7, .y = 8 } } };
  sample->b = (SerdataKeyNestedFinalImplicit2Subtype1) { .c = { .e = { .x = 11, .y = 12 }, .f = { .x = 13, .y = 14 } }, .d = { .e = { .x = 15, .y = 16 }, .f = { .x = 17, .y = 18 } } };
  return sample;
}

static void *init_SerdataKeyNestedMutableImplicit (void)
{
  SerdataKeyNestedMutableImplicit *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->d = (SerdataKeyNestedMutableImplicitSubtype) { .x = 1, .y = 2, .z = { .a = 3, .b = 4, .c = 5 } };
  sample->e = (SerdataKeyNestedMutableImplicitSubtype) { .x = 11, .y = 12, .z = { .a = 13, .b = 14, .c = 15 } };
  sample->f = 20;
  return sample;
}

static void *init_SerdataKeyInheritMutable (void)
{
  SerdataKeyInheritMutable *sample = ddsrt_malloc (sizeof (*sample));
  memset (sample, 0, sizeof (*sample));
  sample->a = (SerdataKeyInheritMutableNested) { .nx = 1, .ny = 2, .nz = 3 };
  sample->b = 4;
  sample->c = 5;
  sample->parent.bx = (SerdataKeyInheritMutableNested) { .nx = 6, .ny = 7, .nz = 8 };
  sample->parent.by = 9;
  sample->parent.bz = 10;
  return sample;
}


typedef void * (*init_fn) (void);
typedef unsigned char raw[];

static const unsigned char *serdata_default_keybuf (const struct dds_serdata_default *d)
{
  assert(d->key.buftype != KEYBUFTYPE_UNSET);
  return (d->key.buftype == KEYBUFTYPE_STATIC) ? d->key.u.stbuf : d->key.u.dynbuf;
}

static size_t alignN(const size_t off, const size_t align)
{
  return (off + align - 1) & ~(align - 1);
}

static void print_check_cdr (const struct dds_serdata_default *sd, const unsigned char *exp_cdr, size_t exp_cdr_sz)
{
  printf("CDR (expected/actual):\n");
  for (uint32_t i = 0; i < exp_cdr_sz; i++)
    printf ("%02x%s", (uint8_t) exp_cdr[i], ((i % 4) == 3) ? " " : "");
  printf("\n");

  if (sd->pos == exp_cdr_sz && memcmp (sd->data, exp_cdr, exp_cdr_sz) == 0)
    printf("== match ==\n");
  else
  {
    for (uint32_t i = 0; i < sd->pos; i++)
      printf ("%02x%s", (uint8_t) sd->data[i], ((i % 4) == 3) ? " " : "");
    printf("\n");
  }
  fflush (stdout);
}

struct expected_keyhash {
  const unsigned char *cdr; // Big-endian PLAIN_CDR2 key-holder
  size_t size;
  size_t max_size;          // Maximum over all values of this type
};

#define KEYHASH(max_size, ...) { (raw){ __VA_ARGS__ }, sizeof ((raw){ __VA_ARGS__ }), (max_size) }

static void check_key_keyhash (struct dds_serdata_default *sd, const unsigned char *expected_key_xcdrv2,
                              size_t expected_key_sz_xcdrv2, const struct expected_keyhash *keyhash)
{
  // Serdata stores the key-only sample in XCDR2 for both data representations.
  CU_ASSERT_MEMEQ_FATAL (serdata_default_keybuf (sd), sd->key.keysize, expected_key_xcdrv2, expected_key_sz_xcdrv2);

  struct ddsi_keyhash kh, expected;
  ddsrt_md5_state_t md5st;
  ddsrt_md5_init (&md5st);
  ddsrt_md5_append (&md5st, keyhash->cdr, (uint32_t) keyhash->size);
  ddsrt_md5_finish (&md5st, expected.value);

  ddsi_serdata_get_keyhash (&sd->c, &kh, true);
  CU_ASSERT_MEMEQ_FATAL (kh.value, sizeof (kh.value), expected.value, sizeof (expected.value));

  CU_ASSERT_LEQ_FATAL (keyhash->size, keyhash->max_size);
  if (keyhash->max_size <= sizeof (expected.value))
  {
    memset (expected.value, 0, sizeof (expected.value));
    memcpy (expected.value, keyhash->cdr, keyhash->size);
  }
  ddsi_serdata_get_keyhash (&sd->c, &kh, false);
  CU_ASSERT_MEMEQ_FATAL (kh.value, sizeof (kh.value), expected.value, sizeof (expected.value));
}

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN
#define MAKE_ENCHDR(what) DDSI_RTPS_##what##_LE
#else
#define MAKE_ENCHDR(what) DDSI_RTPS_##what##_BE
#endif

CU_Test(ddsc_serdata, received_key_padding)
{
  const SerdataKeyOrderedChoice choice = {
    .u = { ._d = 's', ._u.fields = { .a = 1, .b = 2, .c = UINT64_C(0x1122334455667788) } }
  };
  struct {
    const dds_topic_descriptor_t *desc;
    const void *sample;
    unsigned char prefix[4];
  } tests[] = {
    /* Nonzero alignment padding before the 64-bit key field. */
    { &SerdataKeyOrder_desc, &choice.u._u.fields, { 1, 0xa1, 0xa2, 0xa3 } },
    { &SerdataKeyOrderedChoice_desc, &choice, { 's', 1, 0xa2, 0xa3 } }
  };
  struct {
    struct dds_cdr_header hdr;
    uint64_t c;
  } orders[] = {
    { { DDSI_RTPS_CDR2_LE, 0 }, ddsrt_toLE8u (choice.u._u.fields.c) },
    { { DDSI_RTPS_CDR2_BE, 0 }, ddsrt_toBE8u (choice.u._u.fields.c) }
  };
  dds_entity_t pp = create_pp (0);
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_entity_t topic = dds_create_topic (pp, tests[i].desc, "ReceivedKeyPadding", NULL, NULL);
    CU_ASSERT_GT_FATAL (topic, 0);
    const struct ddsi_sertype *type;
    CU_ASSERT_EQ_FATAL (dds_get_entity_sertype (topic, &type), DDS_RETCODE_OK);
    struct ddsi_serdata *data;
    CU_ASSERT_EQ_FATAL (ddsi_serdata_from_sample_err (&data, type, SDK_DATA, tests[i].sample), DDS_RETCODE_OK);
    for (size_t j = 0; j < sizeof (orders) / sizeof (orders[0]); j++)
    {
      ddsrt_iovec_t iov[] = {
        { .iov_base = &orders[j].hdr, .iov_len = sizeof (orders[j].hdr) },
        { .iov_base = tests[i].prefix, .iov_len = sizeof (tests[i].prefix) },
        { .iov_base = &orders[j].c, .iov_len = sizeof (orders[j].c) }
      };
      struct ddsi_serdata *key;
      CU_ASSERT_EQ_FATAL (ddsi_serdata_from_ser_iov_err (&key, type, SDK_KEY, 3, iov, iov[0].iov_len + iov[1].iov_len + iov[2].iov_len), DDS_RETCODE_OK);
      CU_ASSERT (ddsi_serdata_eqkey (key, data));
      CU_ASSERT_EQ (key->hash, data->hash);
      ddsi_serdata_unref (key);
    }
    ddsi_serdata_unref (data);
    CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
  }
  CU_ASSERT_EQ (dds_delete (DDS_CYCLONEDDS_HANDLE), DDS_RETCODE_OK);
}

CU_Test(ddsc_serdata, reordered_mutable_key)
{
  const CdrStreamKeySize_two_empty_keys_mutable empty = { .first.payload = 23, .second.payload = 42 };
  const SerdataKeyOrderFinalNestedMutable nested = { .x = 10, .z = { .a = 1, .c = 3 } };
  /* Each parameter list is in the reverse of local declaration order. */
  unsigned char empty1[] = { SER_PHDR_EXT(0,0,7), SER_PHDR_EXT(0,0,2), SER_PHDR_END() };
  unsigned char empty2[] = { SER_DHEADER(16), SER_EMHEADER(0,4,7), SER_NEXTINT(0), SER_EMHEADER(0,4,2), SER_NEXTINT(0) };
  unsigned char nested1[] = { 10,0,0,0, SER_PHDR_EXT(0,8,1), SER64(3), SER_PHDR_EXT(0,4,3), 1,0,0,0, SER_PHDR_END() };
  unsigned char nested2[] = { 10,0,0,0, SER_DHEADER(17), SER_EMHEADER(0,3,1), SER64(3), SER_EMHEADER(0,0,3), 1,0,0,0 };
  const struct {
    const dds_topic_descriptor_t *desc;
    const void *sample;
    struct dds_cdr_header hdr;
    unsigned char *key;
    size_t size;
  } tests[] = {
    { &CdrStreamKeySize_two_empty_keys_mutable_desc, &empty, { MAKE_ENCHDR(PL_CDR), 0 }, empty1, sizeof (empty1) },
    { &CdrStreamKeySize_two_empty_keys_mutable_desc, &empty, { MAKE_ENCHDR(PL_CDR2), 0 }, empty2, sizeof (empty2) },
    { &SerdataKeyOrderFinalNestedMutable_desc, &nested, { MAKE_ENCHDR(CDR), 0 }, nested1, sizeof (nested1) },
    { &SerdataKeyOrderFinalNestedMutable_desc, &nested, { MAKE_ENCHDR(CDR2), ddsrt_toBE2u (3) }, nested2, sizeof (nested2) }
  };
  dds_entity_t pp = create_pp (0);
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_entity_t topic = dds_create_topic (pp, tests[i].desc, "ReorderedMutableKey", NULL, NULL);
    CU_ASSERT_GT_FATAL (topic, 0);
    const struct ddsi_sertype *type;
    CU_ASSERT_EQ_FATAL (dds_get_entity_sertype (topic, &type), DDS_RETCODE_OK);
    struct ddsi_serdata *data, *key;
    CU_ASSERT_EQ_FATAL (ddsi_serdata_from_sample_err (&data, type, SDK_DATA, tests[i].sample), DDS_RETCODE_OK);
    struct dds_cdr_header hdr = tests[i].hdr;
    ddsrt_iovec_t iov[] = {
      { .iov_base = &hdr, .iov_len = sizeof (hdr) },
      { .iov_base = tests[i].key, .iov_len = (ddsrt_iov_len_t) tests[i].size }
    };
    CU_ASSERT_EQ_FATAL (ddsi_serdata_from_ser_iov_err (&key, type, SDK_KEY, 2, iov, sizeof (hdr) + tests[i].size), DDS_RETCODE_OK);
    CU_ASSERT (ddsi_serdata_eqkey (key, data));
    CU_ASSERT_EQ (key->hash, data->hash);
    ddsi_serdata_unref (key);
    ddsi_serdata_unref (data);
    CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
  }
  CU_ASSERT_EQ (dds_delete (DDS_CYCLONEDDS_HANDLE), DDS_RETCODE_OK);
}

CU_Test(ddsc_serdata, key_serialization)
{
  struct expected_key {
    uint16_t top_level_enc;           // encoding for the top-level type of the (key) CDR
    const unsigned char * data;       // CDR data
    size_t data_sz;                   // CDR data length
    const unsigned char * key;        // CDR for key-only sample
    size_t key_sz;                    // length of key CDR
  };

  const struct {
    const dds_topic_descriptor_t *desc;
    init_fn init;
    struct expected_key xcdrv[2];
    struct expected_keyhash keyhash;
  } tests[] = {
    { &SerdataKeyOrder_desc, init_SerdataKeyOrder,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,2,0,0,0,0,0,0,SER64(3)
        }, 16,
        (raw){
          1,0,0,0,0,0,0,0,SER64(3)
        }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          1,2,0,0,SER64(3)
        }, 12,
        (raw){
          1,0,0,0,SER64(3)
        }, 12
      } },
      KEYHASH(12, 1,0,0,0,SER64BE(3))
    },
    { &SerdataKeyOrderId_desc, init_SerdataKeyOrderId,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,2,0,0,0,0,0,0,SER64(3)
        }, 16,
        (raw){
          1,0,0,0,0,0,0,0,SER64(3)
        }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          1,2,0,0,SER64(3)
        }, 12,
        (raw){
          1,0,0,0,SER64(3)
        }, 12
      } },
      KEYHASH(9, SER64BE(3),1)
    },
    { &SerdataKeyOrderHashId_desc, init_SerdataKeyOrderHashId,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,2,0,0,0,0,0,0,SER64(3)
        }, 16,
        (raw){
          1,0,0,0,0,0,0,0,SER64(3)
        }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          1,2,0,0,SER64(3)
        }, 12,
        (raw){
          1,0,0,0,SER64(3)
        }, 12
      } },
      KEYHASH(9, SER64BE(3),1)
    },
    { &SerdataKeyOrderAppendable_desc, init_SerdataKeyOrderAppendable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,2,0,0,0,0,0,0,SER64(3)
        }, 16,
        (raw){
          1,0,0,0,0,0,0,0,SER64(3)
        }, 16
      }, {
        MAKE_ENCHDR(D_CDR2),
        (raw){
          SER_DHEADER(12),1,2,0,0,
          SER64(3)
        }, 16,
        (raw){
          SER_DHEADER(12),1,0,0,0,
          SER64(3)
        }, 16
      } },
      KEYHASH(9, SER64BE(3),1)
    },
    { &SerdataKeyOrderMutable_desc, init_SerdataKeyOrderMutable,
      { {
        MAKE_ENCHDR(PL_CDR),
        (raw){
          SER_PHDR_EXT(0,4,3),1,0,0,0,
          SER_PHDR_EXT(0,4,2),2,0,0,0,
          SER_PHDR_EXT(0,8,1),SER64(3),
          SER_PHDR_END(),
        }, 56,
        (raw){
          SER_PHDR_EXT(0,4,3),1,0,0,0,
          SER_PHDR_EXT(0,8,1),SER64(3),
          SER_PHDR_END(),
        }, 40
      }, {
        MAKE_ENCHDR(PL_CDR2),
        (raw){
          SER_DHEADER(28),
          SER_EMHEADER(0,0,3),1,0,0,0,
          SER_EMHEADER(0,0,2),2,0,0,0,
          SER_EMHEADER(0,3,1),SER64(3)
        }, 32,
        (raw){
          SER_DHEADER(20),
          SER_EMHEADER(0,0,3),1,0,0,0,
          SER_EMHEADER(0,3,1),SER64(3)
        }, 24
      } },
      KEYHASH(9, SER64BE(3),1)
    },
    { &SerdataKeyOrderFinalNestedMutable_desc, init_SerdataKeyOrderFinalNestedMutable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          10,20,0,0,
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,4,2),2,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
        }, 60,
        (raw){
          10,0,0,0,
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
        }, 44
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          10,20,0,0,
            SER_DHEADER(28),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,0,2),2,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 36,
        (raw){
          10,0,0,0,
            SER_DHEADER(20),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 28
      } },
      KEYHASH(10, SER64BE(3),1, 10)
    },
    { &SerdataKeyOrderFinalNestedNonKeyMutable_desc, init_SerdataKeyOrderFinalNestedNonKeyMutable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          10,20,0,0,
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,4,2),2,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
        }, 60,
        (raw){
          10,
          0,0,0 // padding
        }, 1
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          10,20,0,0,
            SER_DHEADER(28),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,0,2),2,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 36,
        (raw){
          10,
          0,0,0, // padding
        }, 1
      } },
      KEYHASH(1, 10)
    },
    { &SerdataKeyOrderFinalNestedNonKeyAppendable_desc, init_SerdataKeyOrderFinalNestedNonKeyAppendable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          10,20,0,0,
          SER_PHDR_EXT(0,16,1),
            1,2,
            0,0, // padding
            0,0,0,0, // more padding because of XCDR1 alignment rules
            SER64(3),
        }, 32,
        (raw){
          10,
          0,0,0 // padding
        }, 1
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          10,20,
          1, // optional: present
            0, // padding
            SER_DHEADER(12),
            1,2,
            0,0, // padding
            SER64(3)
        }, 20,
        (raw){
          10,
          0,0,0, // padding
        }, 1
      } },
      KEYHASH(1, 10)
    },
    { &SerdataKeyOrderAppendableNestedMutable_desc, init_SerdataKeyOrderAppendableNestedMutable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          10,20,0,0,
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,4,2),2,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
        }, 60,
        (raw){
          10,0,0,0,
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
        }, 44
      }, {
        MAKE_ENCHDR(D_CDR2),
        (raw){
          SER_DHEADER(36),10,20,0,0,
            SER_DHEADER(28),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,0,2),2,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 40,
        (raw){
          SER_DHEADER(28),10,0,0,0,
            SER_DHEADER(20),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 32
      } },
      KEYHASH(10, SER64BE(3),1, 10)
    },
    { &SerdataKeyOrderMutableNestedMutable_desc, init_SerdataKeyOrderMutableNestedMutable,
      { {
        MAKE_ENCHDR(PL_CDR),
        (raw){
          SER_PHDR_EXT(0,4,3),10,0,0,0,
          SER_PHDR_EXT(0,4,2),20,0,0,0,
          SER_PHDR_EXT(0,56,1),
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,4,2),2,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
          SER_PHDR_END(),
        }, 104,
        (raw){
          SER_PHDR_EXT(0,4,3),10,0,0,0,
          SER_PHDR_EXT(0,40,1),
            SER_PHDR_EXT(0,4,3),1,0,0,0,
            SER_PHDR_EXT(0,8,1),SER64(3),
            SER_PHDR_END(),
          SER_PHDR_END(),
        }, 72
      }, {
        MAKE_ENCHDR(PL_CDR2),
        (raw){
          SER_DHEADER(56),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,0,2),20,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(32),
            SER_DHEADER(28),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,0,2),2,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 60,
        (raw){
          SER_DHEADER(40),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(24),
            SER_DHEADER(20),
            SER_EMHEADER(0,0,3),1,0,0,0,
            SER_EMHEADER(0,3,1),SER64(3)
        }, 44
      } },
      KEYHASH(10, SER64BE(3),1, 10)
    },
    { &SerdataKeyOrderMutableNestedAppendable_desc, init_SerdataKeyOrderMutableNestedAppendable,
      { {
        0 // not supported
      }, {
        MAKE_ENCHDR(PL_CDR2),
        (raw){
          SER_DHEADER(40),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,0,2),20,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(16),
            SER_DHEADER(12),1,2,0,0,
            SER64(3)
        }, 44,
        (raw){
          SER_DHEADER(32),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(16),
            SER_DHEADER(12),1,0,0,0,
            SER64(3)
        }, 36
      } },
      KEYHASH(10, SER64BE(3),1, 10)
    },
    { &SerdataKeyOrderMutableNestedFinal_desc, init_SerdataKeyOrderMutableNestedFinal,
      { {
        MAKE_ENCHDR(PL_CDR),
        (raw){
          SER_PHDR_EXT(0,4,3),10,0,0,0,
          SER_PHDR_EXT(0,4,2),20,0,0,0,
          SER_PHDR_EXT(0,16,1),
            1,2,0,0,
            0,0,0,0, // padding
            SER64(3),
          SER_PHDR_END()
        }, 64,
        (raw){
          SER_PHDR_EXT(0,4,3),10,0,0,0,
          SER_PHDR_EXT(0,16,1),
            1,0,0,0,
            0,0,0,0, // padding
            SER64(3),
          SER_PHDR_END()
        }, 48
      }, {
        MAKE_ENCHDR(PL_CDR2),
        (raw){
          SER_DHEADER(36),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,0,2),20,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(12),
            1,2,0,0,
            SER64(3)
        }, 40,
        (raw){
          SER_DHEADER(28),
          SER_EMHEADER(0,0,3),10,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(12),
            1,0,0,0,
            SER64(3)
        }, 32
      } },
      KEYHASH(13, 1,0,0,0,SER64BE(3), 10)
    },
    { &CdrStreamKeySize_t11_desc, init_CdrStreamKeySize_t11,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ SER32(4),'a','b','c',0,SER64(3) }, 16,
        (raw){ SER32(4),'a','b','c',0,SER64(3) }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ SER32(4),'a','b','c',0,SER64(3) }, 16,
        (raw){ SER32(4),'a','b','c',0,SER64(3) }, 16
      } },
      KEYHASH(16, SER32BE(4),'a','b','c',0,SER64BE(3))
    },
    // The 'w' case makes the maximum key 17 bytes even when no case is active.
    { &SerdataKeyCharChoice_desc, init_SerdataKeyCharChoice,
      { { MAKE_ENCHDR(CDR),  (raw){ 'a','x','a','b' }, 4, (raw){ 'a','b',0,0 }, 2 },
        { MAKE_ENCHDR(CDR2), (raw){ 'a','x','a','b' }, 4, (raw){ 'a','b',0,0 }, 2 } },
      KEYHASH(17, 'a','b')
    },
    { &SerdataKeyCharChoice_desc, init_SerdataKeyCharChoiceNoCase,
      { { MAKE_ENCHDR(CDR),  (raw){ 'a','x','n',0 }, 3, (raw){ 'n',0,0,0 }, 1 },
        { MAKE_ENCHDR(CDR2), (raw){ 'a','x','n',0 }, 3, (raw){ 'n',0,0,0 }, 1 } },
      KEYHASH(17, 'n')
    },
    { &SerdataKeyCharDiscriminator_desc, init_SerdataKeyCharDiscriminator,
      { { MAKE_ENCHDR(CDR),  (raw){ 'a','b',0,0 }, 2, (raw){ 'a',0,0,0 }, 1 },
        { MAKE_ENCHDR(CDR2), (raw){ 'a','b',0,0 }, 2, (raw){ 'a',0,0,0 }, 1 } },
      KEYHASH(1, 'a')
    },
    { &SerdataKeyAggregateChoice_desc, init_SerdataKeyAggregateChoice,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ 's',1,2,0,0,0,0,0,SER64(3) }, 16,
        (raw){ 's',1,0,0,0,0,0,0,SER64(3) }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ 's',0,0,0,SER_DHEADER(12),1,2,0,0,SER64(3) }, 20,
        (raw){ 's',0,0,0,SER_DHEADER(12),1,0,0,0,SER64(3) }, 20
      } },
      // PLAIN_CDR2 omits the appendable header and serializes c (id 1) before a (id 3).
      KEYHASH(16, 's',0,0,0,SER64BE(3),1)
    },
    { &SerdataKeyAggregateChoice_desc, init_SerdataKeyAggregateChoiceSequence,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ 'q',0,0,0,SER32(2),1,2,3,4,5,6,0,0 }, 14,
        (raw){ 'q',0,0,0,SER32(2),1,3,4,6 }, 12
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ 'q',0,0,0,SER_DHEADER(10),SER32(2),1,2,3,4,5,6,0,0 }, 18,
        (raw){ 'q',0,0,0,SER_DHEADER(8),SER32(2),1,3,4,6 }, 16
      } },
      // Each element contributes last (id 1) and first (id 3) to the direct KeyHash.
      KEYHASH(16, 'q',0,0,0,SER_DHEADERBE(8),SER32BE(2),3,1,6,4)
    },
    { &SerdataKeyExternal_desc, init_SerdataKeyExternal,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ 2,0,0,0,0,0,0,0,SER64(UINT64_C(0x100000001)),3,0,0,0 }, 17,
        (raw){ 2,0,0,0,0,0,0,0,SER64(UINT64_C(0x100000001)) }, 16
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ 2,0,0,0,SER64(UINT64_C(0x100000001)),3,0,0,0 }, 13,
        (raw){ 2,0,0,0,SER64(UINT64_C(0x100000001)) }, 12
      } },
      KEYHASH(9, SER64BE(UINT64_C(0x100000001)),2)
    },
    { &CdrStreamKeySize_t32_desc, init_CdrStreamKeySize_t32,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ 0x12,0,0,0,SER32(2),0x34,0x56,0,0 }, 10,
        (raw){ 0x12,0,0,0,SER32(2),0x34,0x56,0,0 }, 10
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ 0x12,0,0,0,SER32(2),0x34,0x56,0,0 }, 10,
        (raw){ 0x12,0,0,0,SER32(2),0x34,0x56,0,0 }, 10
      } },
      KEYHASH(11, 0x12,0,0,0,SER32BE(2),0x34,0x56)
    },
    { &CdrStreamKeySize_t47_desc, init_CdrStreamKeySize_t47,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ SER32(2),7,0,0,0 }, 5,
        (raw){ SER32(2) }, 4
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ SER32(2),7,0,0,0 }, 5,
        (raw){ SER32(2) }, 4
      } },
      KEYHASH(4, SER32BE(2))
    },
    { &SerdataKeyString_desc, init_SerdataKeyString,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13,
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13,
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13
      } },
      KEYHASH(SIZE_MAX, 1,0,0,0, SER32BE(5),'t','e','s','t','\0')
    },
    { &SerdataKeyStringBounded_desc, init_SerdataKeyStringBounded,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,0,0,0,
          SER32(3),'t','s','\0',
          0 // padding
        }, 11,
        (raw){
          1,0,0,0,
          SER32(3),'t','s','\0',
          0 // padding
        }, 11
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          1,0,0,0,
          SER32(3),'t','s','\0',
          0 // padding
        }, 11,
        (raw){
          1,0,0,0,
          SER32(3),'t','s','\0',
          0 // padding
        }, 11
      } },
      KEYHASH(12, 1,0,0,0, SER32BE(3),'t','s','\0')
    },
    { &SerdataKeyStringAppendable_desc, init_SerdataKeyStringAppendable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13,
        (raw){
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 13
      }, {
        MAKE_ENCHDR(D_CDR2),
        (raw){
          SER_DHEADER(13),
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 17,
        (raw){
          SER_DHEADER(13),
          1,0,0,0,
          SER32(5),'t','e','s','t','\0',
          0,0,0 // padding
        }, 17
      } },
      KEYHASH(SIZE_MAX, 1,0,0,0,SER32BE(5),'t','e','s','t','\0')
    },
    { &SerdataKeyStringBoundedAppendable_desc, init_SerdataKeyStringBoundedAppendable,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          1,0,0,0,
          SER32(4),'t','s','t','\0'
        }, 12,
        (raw){
          1,0,0,0,
          SER32(4),'t','s','t','\0'
        }, 12
      }, {
        MAKE_ENCHDR(D_CDR2),
        (raw){
          SER_DHEADER(12),
          1,0,0,0,
          SER32(4),'t','s','t','\0'
        }, 16,
        (raw){
          SER_DHEADER(12),
          1,0,0,0,
          SER32(4),'t','s','t','\0'
        }, 16
      } },
      KEYHASH(12, 1,0,0,0, SER32BE(4),'t','s','t','\0')
    },
    { &SerdataKeyArr_desc, init_SerdataKeyArr,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          0,1,2,3,4,5,6,7,8,9,10,11
        }, 12,
        (raw){
          0,1,2,3,4,5,6,7,8,9,10,11
        }, 12
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          0,1,2,3,4,5,6,7,8,9,10,11
        }, 12,
        (raw){
          0,1,2,3,4,5,6,7,8,9,10,11
        }, 12
      } },
      KEYHASH(12, 0,1,2,3,4,5,6,7,8,9,10,11)
    },
    { &SerdataKeyArrStrBounded_desc, init_SerdataKeyArrStrBounded,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          SER32(3),'t','s','\0',
          0, /* padding */
          SER32(3),'t','s','\0',
          0 /* padding */
        }, 15,
        (raw){
          SER32(3),'t','s','\0',
          0, /* padding */
          SER32(3),'t','s','\0',
          0 /* padding */
        }, 15
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          SER_DHEADER(15),
          SER32(3),'t','s','\0',
          0, /* padding */
          SER32(3),'t','s','\0',
          0 /* padding */
        }, 19,
        (raw){
          SER_DHEADER(15),
          SER32(3),'t','s','\0',
          0, /* padding */
          SER32(3),'t','s','\0',
          0 /* padding */
        }, 19
      } },
      KEYHASH(19, SER_DHEADERBE(15), SER32BE(3),'t','s','\0', 0, SER32BE(3),'t','s','\0')
    },
    { &SerdataKeyNestedFinalImplicit_desc, init_SerdataKeyNestedFinalImplicit,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          // d
          1,2,
            3,4,0,0,0,0,SER64(5),
          // e
          11,12,
            13,14,0,0,0,0,SER64(15),
          // f
          SER32(20)
        }, 36,
        (raw){
          // d
          1,2,
            3,0,0,0,0,0,SER64(5),
          // f
          SER32(20)
        }, 20
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          // d
          1,2,
            3,4,SER64(5),
          // e
          11,12,
            13,14,SER64(15),
          // f
          SER32(20)
        }, 28,
        (raw){
          // d
          1,2,
            3,0,SER64(5),
          // f
          SER32(20)
        }, 16
      } },
      KEYHASH(18, SER32BE(20), 3,0,0,0, SER64BE(5), 2,1)
    },
    { &SerdataKeyNestedFinalImplicit2_desc, init_SerdataKeyNestedFinalImplicit2,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          // a
          1,2,3,4,
          5,6,7,8,
          // b
          11,12,13,14,
          15,16,17,18
        }, 16,
        (raw){
          // a
          1,2,
          5,6
        }, 4
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          // a
          1,2,3,4,
          5,6,7,8,
          // b
          11,12,13,14,
          15,16,17,18
        }, 16,
        (raw){
          // a
          1,2,
          5,6
        }, 4
      } },
      KEYHASH(4, 1,2,5,6)
    },
    { &SerdataKeyNestedMutableImplicit_desc, init_SerdataKeyNestedMutableImplicit,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          // d
          SER_PHDR_EXT(0,4,3),1,0,0,0,
          SER_PHDR_EXT(0,4,2),2,0,0,0,
          SER_PHDR_EXT(0,16,1),
            3,4,0,0,
            0,0,0,0, // padding
            SER64(5),
          SER_PHDR_END(),
          // e
          SER_PHDR_EXT(0,4,3),11,0,0,0,
          SER_PHDR_EXT(0,4,2),12,0,0,0,
          SER_PHDR_EXT(0,16,1),
            13,14,0,0,
            0,0,0,0, // padding
            SER64(15),
          SER_PHDR_END(),
          // f
          SER32(20)
        }, 132,
        (raw){
          // d
          SER_PHDR_EXT(0,4,3),1,0,0,0,
          SER_PHDR_EXT(0,4,2),2,0,0,0,
          SER_PHDR_EXT(0,16,1),
            3,0,0,0,
            0,0,0,0, // padding
            SER64(5),
          SER_PHDR_END(),
          // f
          SER32(20)
        }, 68
      }, {
        MAKE_ENCHDR(D_CDR2),
        (raw){
          SER_DHEADER(84),
          // d
          SER_DHEADER(36),
          SER_EMHEADER(0,0,3),1,0,0,0,
          SER_EMHEADER(0,0,2),2,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(12),
            3,4,0,0,
            SER64(5),
          // e
          SER_DHEADER(36),
          SER_EMHEADER(0,0,3),11,0,0,0,
          SER_EMHEADER(0,0,2),12,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(12),
            13,14,0,0,
            SER64(15),
          // f
          SER32(20)
        }, 88,
        (raw){
          SER_DHEADER(44),
          // d
          SER_DHEADER(36),
          SER_EMHEADER(0,0,3),1,0,0,0,
          SER_EMHEADER(0,0,2),2,0,0,0,
          SER_EMHEADER(0,4,1),SER_NEXTINT(12),
            3,0,0,0,
            SER64(5),
          SER32(20)
        }, 48
      } },
      KEYHASH(18, SER32BE(20), 3,0,0,0, SER64BE(5), 2,1)
    },
    { &SerdataKeyInheritMutable_desc, init_SerdataKeyInheritMutable,
      { {
        0 // not supported
      }, {
        MAKE_ENCHDR(PL_CDR2),
        (raw){
          SER_DHEADER(70),
          // bx, by, bz
          SER_EMHEADER(0,4,6),
          SER_NEXTINT(10),
            // nx, ny, nz
            SER_DHEADER(6),
            SER16(6),SER16(7),
            SER16(8),
          0,0, // padding
          SER_EMHEADER(0,1,5),SER16(9),
          0,0, // padding
          SER_EMHEADER(0,1,4),SER16(10),
          0,0, // padding
          // a, b, c
          SER_EMHEADER(0,4,3),
          SER_NEXTINT(10),
            // nx, ny, nz
            SER_DHEADER(6),
            SER16(1),SER16(2),
            SER16(3),
          0,0, // padding
          SER_EMHEADER(0,1,2),SER16(4),
          0,0, // padding
          SER_EMHEADER(0,1,1),SER16(5),
          0,0 // padding
        }, 74,
        (raw){
          SER_DHEADER(22),
          // bx, bz
          SER_EMHEADER(0,4,6),
          SER_NEXTINT(8),
            // nx, nz
            SER_DHEADER(4),
            SER16(6),SER16(8),
          SER_EMHEADER(0,1,4),SER16(10),
          0,0 // padding
        }, 26
      } },
      KEYHASH(6, SER16BE(10), SER16BE(8), SER16BE(6))
    },
    { &SerdataKeySequence_desc, init_SerdataKeySequence,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          SER32(2), SER32(5), SER32(6)
        }, 12,
        (raw){
          SER32(2), SER32(5), SER32(6)
        }, 12
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          SER32(2), SER32(5), SER32(6)
        }, 12,
        (raw){
          SER32(2), SER32(5), SER32(6)
        }, 12
      } },
      KEYHASH(SIZE_MAX, SER32BE(2), SER32BE(5), SER32BE(6))
    },
    { &CdrStreamKeySize_empty_key_final_desc, init_CdrStreamKeySize_empty_key_final,
      { { MAKE_ENCHDR(CDR), (raw){ SER32(0) }, 4, (raw){ 0 }, 0 },
        { MAKE_ENCHDR(CDR2), (raw){ SER32(0) }, 4, (raw){ 0 }, 0 } },
      { (raw){ 0 }, 0, 0 }
    },
    { &CdrStreamKeySize_empty_key_appendable_desc, init_CdrStreamKeySize_empty_key_appendable,
      { { MAKE_ENCHDR(CDR), (raw){ SER32(0) }, 4, (raw){ 0 }, 0 },
        { MAKE_ENCHDR(D_CDR2), (raw){ SER_DHEADER(4), SER32(0) }, 8, (raw){ SER_DHEADER(0) }, 4 } },
      { (raw){ 0 }, 0, 0 }
    },
    { &CdrStreamKeySize_empty_key_mutable_desc, init_CdrStreamKeySize_empty_key_mutable,
      { { MAKE_ENCHDR(PL_CDR),
          (raw){ SER_PHDR_EXT(0,4,0), SER32(0), SER_PHDR_END() }, 20,
          (raw){ SER_PHDR_EXT(0,0,0), SER_PHDR_END() }, 16 },
        { MAKE_ENCHDR(PL_CDR2),
          (raw){ SER_DHEADER(12), SER_EMHEADER(0,4,0), SER_NEXTINT(4), SER32(0) }, 16,
          (raw){ SER_DHEADER(8), SER_EMHEADER(0,4,0), SER_NEXTINT(0) }, 12 } },
      { (raw){ 0 }, 0, 0 }
    },
    { &CdrStreamKeySize_empty_key_array_desc, init_CdrStreamKeySize_empty_key_array,
      { {
        MAKE_ENCHDR(CDR),
        (unsigned char[68]){ 0 }, 68,
        (raw){ 0 }, 0
      }, {
        MAKE_ENCHDR(CDR2),
        (unsigned char[72]){ SER_DHEADER(68) }, 72,
        (raw){ SER_DHEADER(0) }, 4
      } },
      KEYHASH(4, SER_DHEADERBE(0))
    },
    { &CdrStreamKeySize_empty_key_bseq_desc, init_CdrStreamKeySize_empty_key_bseq,
      { {
        MAKE_ENCHDR(CDR),
        (raw){ SER32(2), SER32(5), SER32(7) }, 12,
        (raw){ SER32(2) }, 4
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){ SER_DHEADER(12), SER32(2), SER32(5), SER32(7) }, 16,
        (raw){ SER_DHEADER(4), SER32(2) }, 8
      } },
      KEYHASH(8, SER_DHEADERBE(4), SER32BE(2))
    },
    { &SerdataKeySequenceStruct_desc, init_SerdataKeySequenceStruct,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          SER32(2), SER32(5), SER32(6), SER32(7), SER32(8)
        }, 20,
        (raw){
          SER32(2), SER32(5), SER32(7),
        }, 12
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          SER_DHEADER(20), SER32(2), SER32(5), SER32(6), SER32(7), SER32(8)
        }, 24,
        (raw){
          SER_DHEADER(12), SER32(2), SER32(5), SER32(7),
        }, 16
      } },
      KEYHASH(SIZE_MAX, SER_DHEADERBE(12), SER32BE(2), SER32BE(5), SER32BE(7))
    },
    { &SerdataKeySequenceStructAppendable_desc, init_SerdataKeySequenceStructAppendable,
      { {
        0 // not supported
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          SER_DHEADER(28), SER32(2), SER_DHEADER(8), SER32(5), SER32(6), SER_DHEADER(8), SER32(7), SER32(8)
        }, 32,
        (raw){
          SER_DHEADER(20), SER32(2), SER_DHEADER(4), SER32(5), SER_DHEADER(4), SER32(7),
        }, 24
      } },
      KEYHASH(SIZE_MAX, SER_DHEADERBE(12), SER32BE(2), SER32BE(5), SER32BE(7))
    },
    { &SerdataKeySequenceNested_desc, init_SerdataKeySequenceNested,
      { {
        MAKE_ENCHDR(CDR),
        (raw){
          SER32(2), SER32(2), SER32(0), SER32(1), SER32(2), SER32(2), SER32(3)
        }, 28,
        (raw){
          SER32(2), SER32(2), SER32(0), SER32(1), SER32(2), SER32(2), SER32(3)
        }, 28
      }, {
        MAKE_ENCHDR(CDR2),
        (raw){
          SER_DHEADER(36), SER32(2), SER_DHEADER(12), SER32(2), SER32(0), SER32(1), SER_DHEADER(12), SER32(2), SER32(2), SER32(3)
        }, 40,
        (raw){
          SER_DHEADER(36), SER32(2), SER_DHEADER(12), SER32(2), SER32(0), SER32(1), SER_DHEADER(12), SER32(2), SER32(2), SER32(3)
        }, 40
      } },
      KEYHASH(SIZE_MAX,
        SER_DHEADERBE(36), SER32BE(2), SER_DHEADERBE(12), SER32BE(2), SER32BE(0), SER32BE(1), SER_DHEADERBE(12), SER32BE(2), SER32BE(2), SER32BE(3))
    },
  };

  static dds_data_representation_id_t data_repr[2] = { DDS_DATA_REPRESENTATION_XCDR1, DDS_DATA_REPRESENTATION_XCDR2 };

  for (uint32_t test_index = 0; test_index < sizeof (tests) / sizeof (tests[0]); test_index++)
  {
    dds_entity_t participant = create_pp (0);
    const struct expected_keyhash *keyhash = &tests[test_index].keyhash;
    const uint32_t supported_representations = dds_stream_supported_data_representations (tests[test_index].desc->m_ops);
    CU_ASSERT_NEQ_FATAL (supported_representations, 0u);

    for (uint32_t dr = 0; dr < sizeof (data_repr) / sizeof (data_repr[0]); dr++)
    {
      const uint32_t representation_flag = data_repr[dr] == DDS_DATA_REPRESENTATION_XCDR1 ? DDS_DATA_REPRESENTATION_FLAG_XCDR1 : DDS_DATA_REPRESENTATION_FLAG_XCDR2;
      tprintf ("\ntest type %s (XCDRv%u)\n", tests[test_index].desc->m_typename, dr + 1);
      if (!(supported_representations & representation_flag))
      {
        tprintf ("xcdrv not supported\n");
        continue;
      }

      dds_qos_t *qos = dds_create_qos ();
      dds_qset_data_representation (qos, 1, (dds_data_representation_id_t[]) { data_repr[dr] });

      char topic_name[100];
      create_unique_topic_name ("ddsc_serdata", topic_name, sizeof (topic_name));
      dds_entity_t tp = dds_create_topic (participant, tests[test_index].desc, topic_name, qos, NULL);
      dds_delete_qos (qos);

      const struct ddsi_sertype *sertype;
      dds_return_t ret = dds_get_entity_sertype (tp, &sertype);
      CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

      void *sample = tests[test_index].init ();

      // Create SDK_DATA serdata from sample
      {
        struct ddsi_serdata *sd0;
        dds_return_t rc = ddsi_serdata_from_sample_err (&sd0, sertype, SDK_DATA, sample);
        CU_ASSERT_EQ_FATAL (rc, 0);
        CU_ASSERT_NEQ_FATAL (sd0, NULL);
        struct dds_serdata_default * const sd = (struct dds_serdata_default *) sd0;

        size_t exp_sz_aligned = alignN (tests[test_index].xcdrv[dr].data_sz, 4);
        tprintf ("Data: ");
        print_check_cdr (sd, tests[test_index].xcdrv[dr].data, exp_sz_aligned);
        CU_ASSERT_EQ (exp_sz_aligned, sd->pos);
        int cmp = memcmp (sd->data, tests[test_index].xcdrv[dr].data, exp_sz_aligned);
        CU_ASSERT_EQ (cmp, 0);

        check_key_keyhash (sd, tests[test_index].xcdrv[1].key, tests[test_index].xcdrv[1].key_sz, keyhash);
        ddsi_serdata_unref (&sd->c);
      }

      // Create SDK_KEY serdata from sample
      {
        struct ddsi_serdata *sd0;
        dds_return_t rc = ddsi_serdata_from_sample_err (&sd0, sertype, SDK_KEY, sample);
        CU_ASSERT_EQ_FATAL (rc, 0);
        CU_ASSERT_NEQ_FATAL (sd0, NULL);
        struct dds_serdata_default * const sd = (struct dds_serdata_default *) sd0;

        size_t exp_sz = tests[test_index].xcdrv[dr].key_sz;
        const unsigned char *exp_data = tests[test_index].xcdrv[dr].key;
        size_t exp_sz_aligned = alignN (exp_sz, 4);
        tprintf ("Key: ");
        print_check_cdr (sd, exp_data, exp_sz_aligned);
        CU_ASSERT_EQ (exp_sz_aligned, sd->pos);
        int cmp = memcmp (sd->data, exp_data, exp_sz_aligned);
        CU_ASSERT_EQ (cmp, 0);

        check_key_keyhash (sd, tests[test_index].xcdrv[1].key, tests[test_index].xcdrv[1].key_sz, keyhash);
        check_from_keyhash (sd0, keyhash->cdr, keyhash->size, keyhash->max_size <= DDS_FIXED_KEY_MAX_SIZE);
        ddsi_serdata_unref (&sd->c);
      }

      // Create serdata from key CDR
      struct dds_cdr_header hdr = { tests[test_index].xcdrv[dr].top_level_enc, 0 };
      {
        ddsrt_iovec_t key_cdr;
        key_cdr.iov_len = (ddsrt_iov_len_t) tests[test_index].xcdrv[dr].key_sz + sizeof (hdr);
        key_cdr.iov_base = ddsrt_malloc (key_cdr.iov_len);
        memcpy (key_cdr.iov_base, &hdr, sizeof (hdr));
        memcpy ((unsigned char *) key_cdr.iov_base + sizeof (hdr), tests[test_index].xcdrv[dr].key, tests[test_index].xcdrv[dr].key_sz);
        struct ddsi_serdata *sd0;
        dds_return_t rc = ddsi_serdata_from_ser_iov_err (&sd0, sertype, SDK_KEY, 1, &key_cdr, key_cdr.iov_len);
        CU_ASSERT_EQ_FATAL (rc, 0);
        CU_ASSERT_NEQ_FATAL (sd0, NULL);
        struct dds_serdata_default *sd = (struct dds_serdata_default *) sd0;
        ddsrt_free (key_cdr.iov_base);

        check_key_keyhash (sd, tests[test_index].xcdrv[1].key, tests[test_index].xcdrv[1].key_sz, keyhash);

        ddsi_serdata_unref (&sd->c);
      }

      // Create serdata from sample CDR
      {
        ddsrt_iovec_t data_cdr;
        data_cdr.iov_len = (ddsrt_iov_len_t) tests[test_index].xcdrv[dr].data_sz + sizeof (hdr);
        data_cdr.iov_base = ddsrt_malloc (data_cdr.iov_len);
        memcpy (data_cdr.iov_base, &hdr, sizeof (hdr));
        memcpy ((unsigned char *) data_cdr.iov_base + sizeof (hdr), tests[test_index].xcdrv[dr].data, tests[test_index].xcdrv[dr].data_sz);
        struct ddsi_serdata *sd0;
        dds_return_t rc = ddsi_serdata_from_ser_iov_err (&sd0, sertype, SDK_DATA, 1, &data_cdr, data_cdr.iov_len);
        CU_ASSERT_EQ_FATAL (rc, 0);
        CU_ASSERT_NEQ_FATAL (sd0, NULL);
        struct dds_serdata_default *sd = (struct dds_serdata_default *) sd0;
        ddsrt_free (data_cdr.iov_base);

        check_key_keyhash (sd, tests[test_index].xcdrv[1].key, tests[test_index].xcdrv[1].key_sz, keyhash);

        ddsi_serdata_unref (&sd->c);
      }

      dds_sample_free (sample, tests[test_index].desc, DDS_FREE_ALL);

    } // iterate data representations
    dds_delete (DDS_CYCLONEDDS_HANDLE);
  } // iterate tests
}
