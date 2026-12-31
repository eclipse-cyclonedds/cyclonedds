// Copyright(c) 2006 to 2021 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <assert.h>

#include "dds/dds.h"
#include "config_env.h"

#include "dds/ddsc/dds_opcodes.h"
#include "dds/ddsrt/align.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "dds/ddsi/ddsi_typelib.h"
#include "dds/ddsi/ddsi_typebuilder.h"
#include "ddsi__xt_impl.h"
#include "dds__types.h"
#include "dds__topic.h"
#include "CdrStreamKeySize.h"
#include "CdrStreamParamHeader.h"
#include "TypeBuilderKeylist.h"
#include "TypeBuilderTypes.h"
#include "SerdataData.h"
#include "CUnit/Test.h"
#include "test_common.h"

static dds_entity_t g_participant = 0;

static void typebuilder_init (void)
{
  g_participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GT_FATAL (g_participant, 0);
}

static void typebuilder_fini (void)
{
  dds_delete (g_participant);
}

static void topic_type_ref (dds_entity_t topic, struct ddsi_type **type)
{
  dds_topic *t;
  dds_return_t ret = dds_topic_pin (topic, &t);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  struct ddsi_sertype *sertype = t->m_stype;
  ret = ddsi_type_ref_local (&t->m_entity.m_domain->gv, type, sertype, DDSI_TYPEID_KIND_COMPLETE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ_FATAL (type, NULL);
  CU_ASSERT_NEQ_FATAL (*type, NULL);
  dds_topic_unpin (t);
}

static void topic_type_unref (dds_entity_t topic, struct ddsi_type *type)
{
  dds_topic *t;
  dds_return_t ret = dds_topic_pin (topic, &t);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ddsi_type_unref (&t->m_entity.m_domain->gv, type);
  dds_topic_unpin (t);
}

static struct ddsi_domaingv *gv_from_topic (dds_entity_t topic)
{
  dds_topic *t;
  dds_return_t ret = dds_topic_pin (topic, &t);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  struct ddsi_domaingv *gv = &t->m_entity.m_domain->gv;
  dds_topic_unpin (t);
  return gv;
}

static bool ti_to_pairs_equal (dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair *a, dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair *b)
{
  if (a->_length != b->_length)
    return false;
  for (uint32_t n = 0; n < a->_length; n++)
  {
    struct DDS_XTypes_TypeObject *to_b = NULL;
    uint32_t m;
    for (m = 0; !to_b && m < b->_length; m++)
    {
      if (!ddsi_typeid_compare_impl (&a->_buffer[n].type_identifier, &b->_buffer[m].type_identifier))
        to_b = &b->_buffer[m].type_object;
    }
    if (!to_b)
      return false;

    dds_ostreamLE_t to_a_ser = { .x = { NULL, 0, 0, DDSI_RTPS_CDR_ENC_VERSION_2 } };
    xcdr2_ser (&a->_buffer[n].type_object, &DDS_XTypes_TypeObject_desc, &to_a_ser);
    dds_ostreamLE_t to_b_ser = { .x = { NULL, 0, 0, DDSI_RTPS_CDR_ENC_VERSION_2 } };
    xcdr2_ser (to_b, &DDS_XTypes_TypeObject_desc, &to_b_ser);

    if (to_a_ser.x.m_index != to_b_ser.x.m_index)
      return false;
    if (memcmp (to_a_ser.x.m_buffer, to_b_ser.x.m_buffer, to_a_ser.x.m_index))
      return false;

    dds_ostreamLE_fini (&to_a_ser, &dds_cdrstream_default_allocator);
    dds_ostreamLE_fini (&to_b_ser, &dds_cdrstream_default_allocator);
  }
  return true;
}

static bool ti_pairs_equal (dds_sequence_DDS_XTypes_TypeIdentifierPair *a, dds_sequence_DDS_XTypes_TypeIdentifierPair *b)
{
    if (a->_length != b->_length)
    return false;
  for (uint32_t n = 0; n < a->_length; n++)
  {
    bool found = false;
    for (uint32_t m = 0; !found && m < b->_length; m++)
    {
      if (!ddsi_typeid_compare_impl (&a->_buffer[n].type_identifier1, &b->_buffer[m].type_identifier1))
      {
        if (ddsi_typeid_compare_impl (&a->_buffer[n].type_identifier2, &b->_buffer[m].type_identifier2))
          return false;
        found = true;
      }
    }
    if (!found)
      return false;
  }
  return true;
}

static bool tmap_equal (ddsi_typemap_t *a, ddsi_typemap_t *b)
{
  return ti_to_pairs_equal (&a->x.identifier_object_pair_minimal, &b->x.identifier_object_pair_minimal)
      && ti_to_pairs_equal (&a->x.identifier_object_pair_complete, &b->x.identifier_object_pair_complete)
      && ti_pairs_equal (&a->x.identifier_complete_minimal, &b->x.identifier_complete_minimal);
}

#define D(n) TypeBuilderTypes_ ## n ## _desc
CU_TheoryDataPoints (ddsc_typebuilder, topic_desc) = {
  CU_DataPoints (const dds_topic_descriptor_t *,
                 &D(t1), &D(t2), &D(t3), &D(t4), &D(t5), &D(t6), &D(t7), &D(t8),
                 &D(t9), &D(t10), &D(t11), &D(t12), &D(t13), &D(t14), &D(t15), &D(t16),
                 &D(t17), &D(t18), &D(t19), &D(t20), &D(t21), &D(t22), &D(t23), &D(t24),
                 &D(t25), &D(t26), &D(t27), &D(t28), &D(t29), &D(t30), &D(t31), &D(t32),
                 &D(t33), &D(t34), &D(t35), &D(t36), &D(t37), &D(t38), /* TODO &D(t39), */
                 &D(t40), &D(t41), &D(t42), &D(t43), &D(t44), &D(t45), &D(t46), &D(t47),
                 &D(t48), &D(t49), &D(t50), &D(t51), &D(t52), &D(t53), &D(t54), &D(t55),
                 &D(t56), &D(t57), &D(t58), &D(t59), &D(t60), &D(t61), &D(t62),
                 &D(t63), &D(t64), &D(t65), &D(t66), &D(t67), &D(t68), &D(t69),
                 &D(t70), &D(t71), &D(t72), &D(t73), &D(t74), &D(t83), &D(t84), &D(t85_reader), &D(t86), &D(t88_enums), &D(t91), &D(t92), &D(t93),
                 &D(EmptyExternal), &SerdataKeyStringBounded_desc, &SerdataEmptyExternalFinal_desc, &SerdataOnlyEmptyExternal_desc,
                 &CdrStreamKeySize_shared_union_key_desc, &CdrStreamKeySize_shared_union_key_offsets_desc,
                 &CdrStreamMutable_newer_desc, &CdrStreamMutable_declared_desc,
                 &TypeBuilderKeylist_selected_first_desc, &TypeBuilderKeylist_ordinary_first_desc ),
};
#undef D

CU_Test(ddsc_typebuilder, create_descriptor_error_preserves_output, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_topic_descriptor_t original = TypeBuilderTypes_t1_desc;
  dds_topic_descriptor_t *desc = &original;
  dds_typeinfo_t *type_info = ddsi_typeinfo_deser (original.type_information.data, original.type_information.sz);
  CU_ASSERT_NEQ_FATAL (type_info, NULL);

  dds_entity_t domain = dds_get_parent (g_participant);
  CU_ASSERT_GT_FATAL (domain, 0);
  dds_return_t ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, domain, type_info, 0, &desc);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (desc, &original);

  dds_entity_t topic = dds_create_topic (g_participant, &original, "TypebuilderTimeout", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, -1, &desc);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (desc, &original);
  CU_ASSERT_EQ_FATAL (dds_delete (topic), DDS_RETCODE_OK);
  dds_free_typeinfo (type_info);
}

static void assert_key_names (const dds_topic_descriptor_t *desc, uint32_t nkeys, const char * const *names)
{
  CU_ASSERT_EQ_FATAL (desc->m_nkeys, nkeys);
  for (uint32_t n = 0; n < nkeys; n++)
    CU_ASSERT_STREQ_FATAL (desc->m_keys[n].m_name, names[n]);
}

CU_Test(ddsc_typebuilder, union_key_rule_matrix)
{
  static const char * const t63_keys[] = { "_d" };
  static const char * const t64_keys[] = { "u" };
  static const char * const t65_keys[] = { "t1.s1" };
  static const char * const t67_keys[] = { "t1.s1._d" };
  static const char * const t68_keys[] = { "t1.s1._d", "t1.s2" };
  static const char * const t69_keys[] = { "t1.s2" };
  static const char * const t73_keys[] = { "u._d" };

  assert_key_names (&TypeBuilderTypes_t63_desc, 1, t63_keys);
  assert_key_names (&TypeBuilderTypes_t64_desc, 1, t64_keys);
  assert_key_names (&TypeBuilderTypes_t65_desc, 1, t65_keys);
  assert_key_names (&TypeBuilderTypes_t66_desc, 0, NULL);
  assert_key_names (&TypeBuilderTypes_t67_desc, 1, t67_keys);
  assert_key_names (&TypeBuilderTypes_t68_desc, 2, t68_keys);
  assert_key_names (&TypeBuilderTypes_t69_desc, 1, t69_keys);
  assert_key_names (&TypeBuilderTypes_t70_desc, 0, NULL);
  assert_key_names (&TypeBuilderTypes_t71_desc, 0, NULL);
  assert_key_names (&TypeBuilderTypes_t72_desc, 0, NULL);
  assert_key_names (&TypeBuilderTypes_t73_desc, 1, t73_keys);
}

CU_Theory((const dds_topic_descriptor_t *desc), ddsc_typebuilder, topic_desc, .init = typebuilder_init, .fini = typebuilder_fini)
{
  char topic_name[100];
  dds_return_t ret;
  dds_entity_t topic;
  struct ddsi_type *type;
  dds_topic_descriptor_t *generated_desc;

  tprintf ("Testing %s [TYPEBUILDER (IDLC)]\n", desc->m_typename);

  create_unique_topic_name ("ddsc_typebuilder", topic_name, sizeof (topic_name));
  topic = dds_create_topic (g_participant, desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);

  // generate a topic descriptor
  topic_type_ref (topic, &type);
  generated_desc = dds_alloc (sizeof (*generated_desc));
  ret = ddsi_topic_descriptor_from_type (gv_from_topic (topic), generated_desc, type);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  // check
  tprintf ("size: %u (%u)\n", generated_desc->m_size, desc->m_size);
  CU_ASSERT_EQ_FATAL (desc->m_size, generated_desc->m_size);
  tprintf ("align: %u (%u)\n", generated_desc->m_align, desc->m_align);
  CU_ASSERT_EQ_FATAL (desc->m_align, generated_desc->m_align);
  tprintf ("flagset: %x (%x)\n", generated_desc->m_flagset, desc->m_flagset);
  CU_ASSERT_EQ_FATAL (desc->m_flagset, generated_desc->m_flagset);
  tprintf ("nkeys: %u (%u)\n", generated_desc->m_nkeys, desc->m_nkeys);
  CU_ASSERT_EQ_FATAL (desc->m_nkeys, generated_desc->m_nkeys);
  for (uint32_t n = 0; n < desc->m_nkeys; n++)
  {
    tprintf("key[%u] name: %s (%s)\n", n, generated_desc->m_keys[n].m_name, desc->m_keys[n].m_name);
    CU_ASSERT_STREQ_FATAL (desc->m_keys[n].m_name, generated_desc->m_keys[n].m_name);
    tprintf("  offset: %u (%u)\n", generated_desc->m_keys[n].m_offset, desc->m_keys[n].m_offset);
    CU_ASSERT_EQ_FATAL (desc->m_keys[n].m_offset, generated_desc->m_keys[n].m_offset);
    tprintf("  index: %u (%u)\n", generated_desc->m_keys[n].m_idx, desc->m_keys[n].m_idx);
    CU_ASSERT_EQ_FATAL (desc->m_keys[n].m_idx, generated_desc->m_keys[n].m_idx);
  }
  tprintf ("typename: %s (%s)\n", generated_desc->m_typename, desc->m_typename);
  CU_ASSERT_STREQ_FATAL (desc->m_typename, generated_desc->m_typename);
  tprintf ("nops: %u (%u)\n", generated_desc->m_nops, desc->m_nops);
  CU_ASSERT_EQ_FATAL (desc->m_nops, generated_desc->m_nops);

  uint32_t ops_cnt_gen = dds_stream_countops (generated_desc->m_ops, generated_desc->m_nkeys, generated_desc->m_keys);
  uint32_t ops_cnt = dds_stream_countops (desc->m_ops, desc->m_nkeys, desc->m_keys);
  tprintf ("ops count: %u (%u)\n", ops_cnt_gen, ops_cnt);
  CU_ASSERT_EQ_FATAL (ops_cnt_gen, ops_cnt);
  for (uint32_t n = 0; n < desc->m_nops; n++)
  {
    if (desc->m_ops[n] != generated_desc->m_ops[n])
    {
      tprintf ("incorrect op at index %u: 0x%08x (0x%08x)\n", n, generated_desc->m_ops[n], desc->m_ops[n]);
      CU_FAIL_FATAL ("different ops");
    }
  }

  tprintf ("typeinfo: %u (%u)\n", generated_desc->type_information.sz, desc->type_information.sz);
  ddsi_typeinfo_t *tinfo = ddsi_typeinfo_deser (desc->type_information.data, desc->type_information.sz);
  ddsi_typeinfo_t *gen_tinfo = ddsi_typeinfo_deser (generated_desc->type_information.data, generated_desc->type_information.sz);
  CU_ASSERT_NEQ_FATAL (ddsi_typeinfo_equal (tinfo, gen_tinfo, DDSI_TYPE_INCLUDE_DEPS), 0);
  ddsi_typeinfo_fini (tinfo);
  ddsrt_free (tinfo);
  ddsi_typeinfo_fini (gen_tinfo);
  ddsrt_free (gen_tinfo);

  tprintf ("typemap: %u (%u)\n", generated_desc->type_mapping.sz, desc->type_mapping.sz);
  ddsi_typemap_t *tmap = ddsi_typemap_deser (desc->type_mapping.data, desc->type_mapping.sz);
  ddsi_typemap_t *gen_tmap = ddsi_typemap_deser (generated_desc->type_mapping.data, generated_desc->type_mapping.sz);
  CU_ASSERT_FATAL (tmap_equal (tmap, gen_tmap));
  ddsi_typemap_fini (tmap);
  ddsrt_free (tmap);
  ddsi_typemap_fini (gen_tmap);
  ddsrt_free (gen_tmap);

  // we don't check restrict_data_representation, this information is not in the type meta-data

  // cleanup
  ddsi_topic_descriptor_fini (generated_desc);
  ddsrt_free (generated_desc);
  topic_type_unref (topic, type);
  tprintf ("\n");
}

CU_Test (ddsc_typebuilder, empty_external)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  const dds_topic_descriptor_t *topic = &TypeBuilderTypes_EmptyExternal_desc;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, topic), DDS_RETCODE_OK);
  TypeBuilderTypes_EmptyExternal src = {
    .id = 73, .marker = TypeBuilderTypes_EmptyPointee__alloc (),
    .nested = { .value = TypeBuilderTypes_EmptyAlias__alloc () },
    .choice = { ._d = 'e', ._u.value = TypeBuilderTypes_EmptyPointee__alloc () }, .payload = 42
  };
  /* In XCDR1 a zero-length optional member of a final struct denotes absence.
     XCDR2 has a separate presence flag for the empty value. */
  for (int present = 0; present <= 1; present++)
  {
    if (present)
      src.extra = TypeBuilderTypes_EmptyPointee__alloc ();
    dds_ostream_t os;
    dds_ostream_init (&os, a, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    CU_ASSERT_FATAL (dds_stream_write_sample (&os, a, &src, &desc));

    TypeBuilderTypes_EmptyExternal dst = { 0 };
    dds_istream_t is;
    dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
    dds_stream_read_sample (&is, &dst, a, &desc);
    CU_ASSERT_EQ (dst.id, 73);
    CU_ASSERT_NEQ (dst.marker, NULL);
    CU_ASSERT_NEQ (dst.nested.value, NULL);
    CU_ASSERT_EQ (dst.extra != NULL, present);
    CU_ASSERT_EQ (dst.choice._d, 'e');
    CU_ASSERT_NEQ (dst.choice._u.value, NULL);
    CU_ASSERT_EQ (dst.payload, 42);
    dds_sample_free (&dst, topic, DDS_FREE_CONTENTS);
    dds_ostream_fini (&os, a);
  }
  dds_sample_free (&src, topic, DDS_FREE_CONTENTS);

  const unsigned char hash[DDS_FIXED_KEY_MAX_SIZE] = { 73 };
  TypeBuilderTypes_EmptyExternal key = { 0 };
  CU_ASSERT_FATAL (dds_stream_read_keyhash (hash, &key, a, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE));
  CU_ASSERT_EQ (key.id, 73);
  CU_ASSERT_NEQ (key.marker, NULL);
  CU_ASSERT_NEQ (key.nested.value, NULL);
  dds_sample_free (&key, topic, DDS_FREE_KEY);
  CU_ASSERT_EQ (key.marker, NULL);
  CU_ASSERT_EQ (key.nested.value, NULL);
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test(ddsc_typebuilder, invalid_toplevel, .init = typebuilder_init, .fini = typebuilder_fini)
{
  char topic_name[100];
  dds_return_t ret;
  dds_entity_t topic;
  struct ddsi_type *type;
  dds_topic_descriptor_t *generated_desc;

  create_unique_topic_name ("ddsc_typebuilder", topic_name, sizeof (topic_name));
  topic = dds_create_topic (g_participant, &TypeBuilderTypes_t2_desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);

  // generate a topic descriptor
  topic_type_ref (topic, &type);
  generated_desc = dds_alloc (sizeof (*generated_desc));
  assert (generated_desc);
  for (uint32_t n = 0; n < type->xt._u.structure.members.length; n++)
  {
    ret = ddsi_topic_descriptor_from_type (gv_from_topic (topic), generated_desc, type->xt._u.structure.members.seq[n].type);
    CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  }

  // cleanup
  ddsrt_free (generated_desc);
  topic_type_unref (topic, type);
}

CU_Test(ddsc_typebuilder, alias_toplevel, .init = typebuilder_init, .fini = typebuilder_fini)
{
  char topic_name[100];
  dds_return_t ret;
  dds_entity_t topic;
  struct ddsi_type *type;
  dds_topic_descriptor_t *generated_desc;

  create_unique_topic_name ("ddsc_typebuilder", topic_name, sizeof (topic_name));
  topic = dds_create_topic (g_participant, &TypeBuilderTypes_t48_desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);

  // generate a topic descriptor
  topic_type_ref (topic, &type);
  generated_desc = dds_alloc (sizeof (*generated_desc));
  assert (generated_desc);
  assert (type->xt._u.structure.members.length == 1);
  assert (type->xt._u.structure.members.seq[0].type->xt._d == DDS_XTypes_TK_ALIAS);
  ret = ddsi_topic_descriptor_from_type (gv_from_topic (topic), generated_desc, type->xt._u.structure.members.seq[0].type);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  // should be able to create a topic
  char topic_name2[100];
  create_unique_topic_name ("ddsc_typebuilder", topic_name2, sizeof (topic_name2));
  const dds_entity_t topic2 = dds_create_topic (g_participant, generated_desc, topic_name2, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic2, 0);

  // verify its type really is the alias
  struct ddsi_type *type2;
  topic_type_ref (topic2, &type2);
  CU_ASSERT_EQ (type2->xt._d, DDS_XTypes_TK_ALIAS);
  topic_type_unref (topic2, type2);

#if 0
  const dds_entity_t wr = dds_create_writer (g_participant, topic2, NULL, NULL);
  CU_ASSERT_GT_FATAL (wr, 0);
  while (true)
  {
    dds_write (wr, &(TypeBuilderTypes_t48){ .t1 = { .n1 = 33 } });
    dds_sleepfor (DDS_SECS (1));
  }
#endif

  // cleanup
  ddsi_topic_descriptor_fini (generated_desc);
  ddsrt_free (generated_desc);
  topic_type_unref (topic, type);
}

CU_Test(ddsc_typebuilder, union_float128_case, .init = typebuilder_init, .fini = typebuilder_fini)
{
  // IDLC doesn't support long double, so create the FLOAT128 case dynamically.
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "float128_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_FLOAT128, "u1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  bool found_case = false;
  for (uint32_t n = 0; n + 3 < desc->m_nops; n++)
  {
    if (DDS_OP (desc->m_ops[n]) == DDS_OP_JEQ4)
    {
      found_case = true;
      CU_ASSERT_EQ_FATAL (DDS_OP_TYPE (desc->m_ops[n]), DDS_OP_VAL_16BY);
      CU_ASSERT_EQ_FATAL (desc->m_ops[n + 1], 1u);
      break;
    }
  }
  CU_ASSERT_FATAL (found_case);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

static void check_descriptor_layout (const dds_topic_descriptor_t *desc, const dds_topic_descriptor_t *generated,
  const void *sample, size_t size, size_t align)
{
  tprintf ("Layout of %s\n", desc->m_typename);
  CU_ASSERT_EQ_FATAL (generated->m_size, size);
  CU_ASSERT_EQ_FATAL (generated->m_align, align);
  CU_ASSERT_EQ (generated->m_nkeys, desc->m_nkeys);

  /* Distinct values in each field expose incorrect offsets and array/sequence
     strides without depending on the ordering of descriptor instructions. */
  dds_ostreamLE_t expected, actual;
  xcdr2_ser (sample, desc, &expected);
  xcdr2_ser (sample, generated, &actual);
  CU_ASSERT_MEMEQ (actual.x.m_buffer, actual.x.m_index, expected.x.m_buffer, expected.x.m_index);
  dds_ostreamLE_fini (&actual, &dds_cdrstream_default_allocator);

  void *decoded;
  xcdr2_deser (expected.x.m_buffer, expected.x.m_index, &decoded, generated);
  xcdr2_ser (decoded, desc, &actual);
  CU_ASSERT_MEMEQ (actual.x.m_buffer, actual.x.m_index, expected.x.m_buffer, expected.x.m_index);
  dds_sample_free (decoded, generated, DDS_FREE_ALL);
  dds_ostreamLE_fini (&actual, &dds_cdrstream_default_allocator);
  dds_ostreamLE_fini (&expected, &dds_cdrstream_default_allocator);
}

static void check_layout_sample (const dds_topic_descriptor_t *desc, const void *sample, size_t size, size_t align)
{
  char topic_name[100];
  create_unique_topic_name ("typebuilder_layout", topic_name, sizeof (topic_name));
  const dds_entity_t topic = dds_create_topic (g_participant, desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  struct ddsi_type *type;
  topic_type_ref (topic, &type);
  dds_topic_descriptor_t generated = { 0 };
  CU_ASSERT_EQ_FATAL (ddsi_topic_descriptor_from_type (gv_from_topic (topic), &generated, type), DDS_RETCODE_OK);
  check_descriptor_layout (desc, &generated, sample, size, align);
  ddsi_topic_descriptor_fini (&generated);
  topic_type_unref (topic, type);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

CU_Test (ddsc_typebuilder, invalid_layout, .init = typebuilder_init, .fini = typebuilder_fini)
{
  char topic_name[100];
  create_unique_topic_name ("typebuilder_invalid_layout", topic_name, sizeof (topic_name));
  const dds_entity_t topic = dds_create_topic (g_participant, &TypeBuilderTypes_t1_desc, topic_name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  struct ddsi_domaingv *gv = gv_from_topic (topic);

  /* The type library rejects inline cycles during validation. Construct a
     resolved graph here to exercise the descriptor builder's own layout
     checks, without allocating objects whose declared sizes overflow. */
  struct ddsi_type scalar = { .xt._d = DDS_XTypes_TK_UINT64 };
  uint32_t array_bound = UINT32_MAX;
  struct ddsi_type array = {
    .xt._d = DDS_XTypes_TK_ARRAY,
    .xt._u.array.c.element_type = &scalar,
    .xt._u.array.bounds = { ._length = 1, ._buffer = &array_bound }
  };
  struct ddsi_type string = {
    .xt._d = DDS_XTypes_TK_STRING8,
    .xt._u.str8.bound = UINT32_MAX
  };
  struct ddsi_type large_string = {
    .xt._d = DDS_XTypes_TK_STRING8,
    .xt._u.str8.bound = UINT32_MAX - 1
  };
  struct ddsi_type discriminator = { .xt._d = DDS_XTypes_TK_UINT32 };
  struct ddsi_type small_scalar = { .xt._d = DDS_XTypes_TK_UINT8 };
  int32_t label = 1;
  struct xt_union_member union_members[2] = {
    { .id = 0, .flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD, .detail.name = "a", .type = &small_scalar,
      .label_seq = { ._length = 1, ._buffer = &label } },
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD, .detail.name = "b", .type = &scalar }
  };
  struct ddsi_type unlabeled_union = {
    .state = DDSI_TYPE_RESOLVED,
    .xt.kind = DDSI_TYPEID_KIND_COMPLETE,
    .xt.id.x._d = DDS_XTypes_EK_COMPLETE,
    .xt._d = DDS_XTypes_TK_UNION,
    .xt._u.union_type.flags = DDS_XTypes_IS_FINAL,
    .xt._u.union_type.detail.type_name = "UnlabeledUnion",
    .xt._u.union_type.disc_type = &discriminator,
    .xt._u.union_type.members = { .length = 2, .seq = union_members }
  };
  struct xt_struct_member members[2] = {
    { .id = 0, .flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD, .detail.name = "value" },
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD, .detail.name = "after", .type = &scalar }
  };
  struct ddsi_type root = {
    .state = DDSI_TYPE_RESOLVED,
    .xt.kind = DDSI_TYPEID_KIND_COMPLETE,
    .xt.id.x._d = DDS_XTypes_EK_COMPLETE,
    .xt._d = DDS_XTypes_TK_STRUCTURE,
    .xt._u.structure.flags = DDS_XTypes_IS_FINAL,
    .xt._u.structure.detail.type_name = "InvalidLayout",
    .xt._u.structure.members.seq = members
  };
  const struct {
    const char *name;
    struct ddsi_type *member_type;
    uint32_t member_count;
  } cases[] = {
    { "inline cycle", &root, 1 },
    { "array size overflow", &array, 1 },
    { "bounded string terminator overflow", &string, 1 },
    { "member alignment overflow", &large_string, 2 },
    { "union member without labels or default", &unlabeled_union, 1 }
  };
  for (size_t n = 0; n < sizeof (cases) / sizeof (cases[0]); n++)
  {
    tprintf ("Rejecting %s\n", cases[n].name);
    root.xt._u.structure.members.length = cases[n].member_count;
    members[0].type = cases[n].member_type;
    dds_topic_descriptor_t generated = { 0 };
    const dds_return_t ret = ddsi_topic_descriptor_from_type (gv, &generated, &root);
    if (ret == DDS_RETCODE_OK)
      ddsi_topic_descriptor_fini (&generated);
    CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  }
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

CU_Test (ddsc_typebuilder, mutable_inheritance_layout, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const TypeBuilderTypes_InheritanceSample sample = {
    .parent = { .parent = { .deepBase = 1 }, .valueA = 2, .valueB = 3 },
    .valueC = 4,
    .sub = { .parent = { .parent = { .deepBase = 5 }, .valueA = 6, .valueB = 7 }, .valueD = 8 },
    .valueE = 9
  };
  check_layout_sample (&TypeBuilderTypes_InheritanceSample_desc, &sample, sizeof (sample), dds_alignof (TypeBuilderTypes_InheritanceSample));
}

static void check_inherited_key (const dds_topic_descriptor_t *idlc, const void *sample, const uint8_t *expected, size_t size)
{
  const dds_entity_t topic = dds_create_topic (g_participant, idlc, "InheritedKey", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_get_typeinfo (topic, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *runtime;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &runtime), DDS_RETCODE_OK);
  CU_ASSERT_MEMEQ_FATAL (runtime->m_ops, runtime->m_nops * sizeof (*runtime->m_ops), idlc->m_ops, idlc->m_nops * sizeof (*idlc->m_ops));
  CU_ASSERT_EQ_FATAL (runtime->m_nkeys, idlc->m_nkeys);
  for (uint32_t k = 0; k < idlc->m_nkeys; k++)
  {
    CU_ASSERT_STREQ (runtime->m_keys[k].m_name, idlc->m_keys[k].m_name);
    CU_ASSERT_EQ (runtime->m_keys[k].m_idx, idlc->m_keys[k].m_idx);
    CU_ASSERT_EQ (runtime->m_keys[k].m_offset, idlc->m_keys[k].m_offset);
  }

  const struct dds_cdrstream_allocator *alloc = &dds_cdrstream_default_allocator;
  const dds_topic_descriptor_t *descs[] = { idlc, runtime };
  for (size_t i = 0; i < sizeof (descs) / sizeof (descs[0]); i++)
  {
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, descs[i]), DDS_RETCODE_OK);
    dds_ostreamBE_t os;
    dds_ostreamBE_init (&os, alloc, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    CU_ASSERT_FATAL (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, alloc, sample, &desc));
    CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, expected, size);
    dds_ostreamBE_fini (&os, alloc);
    dds_cdrstream_desc_fini (&desc, alloc);
  }
  dds_delete_topic_descriptor (runtime);
  dds_free_typeinfo (type_info);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

CU_Test (ddsc_typebuilder, nested_inherited_key_offsets, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const TypeBuilderTypes_t87 forward = {
    .mutable_key.parent.parent = { .n2_1 = 0x1122, .n2_2 = 0x3344 },
    .appendable_key.parent.parent = { .n2_1 = 0x5566, .n2_2 = 0x7788 }
  };
  const TypeBuilderTypes_t88 backward = {
    .ordinary_base = { .n2_1 = 1, .n2_2 = 2 },
    .mutable_key.parent.parent = { .n2_1 = 0x1122, .n2_2 = 0x3344 },
    .final_key.parent.parent = { .n2_1 = 0x5566, .n2_2 = 0x7788 }
  };
  const uint8_t expected[] = { 0x33, 0x44, 0x11, 0x22, 0x77, 0x88, 0x55, 0x66 };
  check_inherited_key (&TypeBuilderTypes_t87_desc, &forward, expected, sizeof (expected));
  check_inherited_key (&TypeBuilderTypes_t88_desc, &backward, expected, sizeof (expected));
}

CU_Test (ddsc_typebuilder, implicit_inherited_key_order, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const TypeBuilderTypes_t89 sample = {
    .value = { .parent = { .late = 30, .early = 5 }, .middle = 15 }, .lead = 1
  };
  const char * const names[] = { "lead", "value.early", "value.middle", "value.late" };
  assert_key_names (&TypeBuilderTypes_t89_desc, 4, names);
  const uint32_t definition_order[] = { 3, 1, 2, 0 };
  for (uint32_t k = 0; k < TypeBuilderTypes_t89_desc.m_nkeys; k++)
    CU_ASSERT_EQ (TypeBuilderTypes_t89_desc.m_keys[k].m_idx, definition_order[k]);
  const uint8_t expected[] = { 1, 5, 15, 30 };
  check_inherited_key (&TypeBuilderTypes_t89_desc, &sample, expected, sizeof (expected));
}

CU_Test (ddsc_typebuilder, final_appendable_inherited_key_order, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const TypeBuilderTypes_t90 sample = {
    .f = { .parent = { .late = 30, .early = 5 }, .middle = 15, .first = 0 },
    .a = { .parent = { .late = 130, .early = 105 }, .middle = 115, .first = 100 }
  };
  const uint8_t expected[] = { 100, 105, 115, 130, 0, 5, 15, 30 };
  check_inherited_key (&TypeBuilderTypes_t90_desc, &sample, expected, sizeof (expected));
}

CU_Test (ddsc_typebuilder, recursive_layout, .init = typebuilder_init, .fini = typebuilder_fini)
{
  TypeBuilderTypes_t76 children[2] = {
    { .parent = { .id = 0x11223344, .tag = 0x51 }, .value = 0x61 },
    { .parent = { .id = 0x22334455, .tag = 0x52 }, .value = 0x62 }
  };
  TypeBuilderTypes_t76 derived = {
    .parent = {
      .id = 0x33445566,
      .children = { ._maximum = 2, ._length = 2, ._buffer = children },
      .tag = 0x53
    },
    .value = 0x63
  };
  TypeBuilderTypes_t77 arrays = {
    .before = 0x71, .values = { derived, children[1] }, .after = UINT64_C (0x1020304050607080)
  };
  TypeBuilderTypes_t78 end = { .before = 0x81, .after = 0x8283 };
  TypeBuilderTypes_t79 link = { .id = UINT64_C (0x2030405060708090), .target = &end, .tag = 0x84 };
  TypeBuilderTypes_t80 optional = { .before = 0x85, .next = &link, .after = 0x8687 };
  TypeBuilderTypes_t82 nodes[2] = {
    { .before = 0x91, .choice = { ._d = 3, ._u.value = UINT64_C (0x30405060708090a0) }, .after = 0x9293 },
    { .before = 0x94, .choice = { ._d = 99, ._u.value = UINT64_C (0x405060708090a0b0) }, .after = 0x9596 }
  };
  TypeBuilderTypes_t82 node = {
    .before = 0xa1,
    .choice = { ._d = 2, ._u.children = { ._maximum = 2, ._length = 2, ._buffer = nodes } },
    .after = 0xa2a3
  };
  const struct {
    const dds_topic_descriptor_t *desc;
    const void *sample;
    size_t size;
    size_t align;
  } cases[] = {
    { &TypeBuilderTypes_t75_desc, &derived.parent, sizeof (derived.parent), dds_alignof (TypeBuilderTypes_t75) },
    { &TypeBuilderTypes_t76_desc, &derived, sizeof (derived), dds_alignof (TypeBuilderTypes_t76) },
    { &TypeBuilderTypes_t77_desc, &arrays, sizeof (arrays), dds_alignof (TypeBuilderTypes_t77) },
    { &TypeBuilderTypes_t80_desc, &optional, sizeof (optional), dds_alignof (TypeBuilderTypes_t80) },
    { &TypeBuilderTypes_t79_desc, &link, sizeof (link), dds_alignof (TypeBuilderTypes_t79) },
    { &TypeBuilderTypes_t81_desc, &node.choice, sizeof (node.choice), dds_alignof (TypeBuilderTypes_t81) },
    { &TypeBuilderTypes_t82_desc, &node, sizeof (node), dds_alignof (TypeBuilderTypes_t82) }
  };
  for (size_t n = 0; n < sizeof (cases) / sizeof (cases[0]); n++)
    check_layout_sample (cases[n].desc, cases[n].sample, cases[n].size, cases[n].align);
}

CU_Test (ddsc_typebuilder, recursive_pointer_layout, .init = typebuilder_init, .fini = typebuilder_fini)
{
  /* IDLC requires complete optional member types. Its nonrecursive pointer
     chain has the same C layout and wire data as this finite recursive sample. */
  dds_dynamic_type_t optional = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE, .name = "recursive_layout_optional"
  });
  dds_dynamic_type_t link = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE, .name = "recursive_layout_link"
  });
  CU_ASSERT_EQ_FATAL (optional.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (link.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t alias = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_ALIAS, .name = "recursive_layout_alias", .base_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&optional))
  });
  CU_ASSERT_EQ_FATAL (alias.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&optional, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT8, "before")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&optional, DDS_DYNAMIC_MEMBER (dds_dynamic_type_ref (&link), "next")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_member_set_optional (&optional, 1, true), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&optional, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT16, "after")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&link, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT64, "id")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&link, DDS_DYNAMIC_MEMBER (alias, "target")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_member_set_external (&link, 1, true), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&link, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT8, "tag")), DDS_RETCODE_OK);

  TypeBuilderTypes_t78 end = { .before = 0x81, .after = 0x8283 };
  TypeBuilderTypes_t79 link_sample = { .id = UINT64_C (0x2030405060708090), .target = &end, .tag = 0x84 };
  TypeBuilderTypes_t80 optional_sample = { .before = 0x85, .next = &link_sample, .after = 0x8687 };
  const struct {
    dds_dynamic_type_t *type;
    const dds_topic_descriptor_t *reference;
    const void *sample;
    size_t size;
    size_t align;
  } cases[] = {
    { &optional, &TypeBuilderTypes_t80_desc, &optional_sample, sizeof (optional_sample), dds_alignof (TypeBuilderTypes_t80) },
    { &link, &TypeBuilderTypes_t79_desc, &link_sample, sizeof (link_sample), dds_alignof (TypeBuilderTypes_t79) }
  };
  for (size_t n = 0; n < sizeof (cases) / sizeof (cases[0]); n++)
  {
    dds_typeinfo_t *type_info;
    CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (cases[n].type, &type_info), DDS_RETCODE_OK);
    dds_topic_descriptor_t *desc;
    CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc), DDS_RETCODE_OK);
    check_descriptor_layout (cases[n].reference, desc, cases[n].sample, cases[n].size, cases[n].align);
    dds_delete_topic_descriptor (desc);
    dds_free_typeinfo (type_info);
  }
  dds_dynamic_type_unref (&optional);
  dds_dynamic_type_unref (&link);
}

CU_Test (ddsc_typebuilder, external_float128_layout, .init = typebuilder_init, .fini = typebuilder_fini)
{
  /* IDLC does not map FLOAT128 to C, but an external member occupies a pointer. */
  struct float128_sample {
    uint8_t before;
    uint64_t (*value)[2];
    uint32_t after;
  };
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE, .name = "external_float128_layout"
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&dtype, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT8, "before")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&dtype, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_FLOAT128, "value")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_member_set_external (&dtype, 1, true), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&dtype, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT32, "after")), DDS_RETCODE_OK);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (&dtype, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *desc;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (desc->m_size, sizeof (struct float128_sample));
  CU_ASSERT_EQ_FATAL (desc->m_align, dds_alignof (struct float128_sample));
  CU_ASSERT_EQ_FATAL (DDS_OP_TYPE (desc->m_ops[2]), DDS_OP_VAL_16BY);
  CU_ASSERT_FATAL (desc->m_ops[2] & DDS_OP_FLAG_EXT);
  CU_ASSERT_EQ (desc->m_ops[3], offsetof (struct float128_sample, value));
  CU_ASSERT_EQ (desc->m_ops[5], offsetof (struct float128_sample, after));

  uint64_t value[2] = { UINT64_C (0x5a5a5a5a5a5a5a5a), UINT64_C (0x5a5a5a5a5a5a5a5a) };
  const struct float128_sample sample = { .before = 0x11, .value = &value, .after = 0x22334455 };
  const uint8_t expected[] = {
    0x11, 0, 0, 0,
    0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a,
    0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a, 0x5a,
    0x55, 0x44, 0x33, 0x22
  };
  dds_ostreamLE_t os;
  xcdr2_ser (&sample, desc, &os);
  CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, expected, sizeof (expected));
  dds_ostreamLE_fini (&os, &dds_cdrstream_default_allocator);
  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

CU_Test(ddsc_typebuilder, union_discriminator_key, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "disc_key_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dtype, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  CU_ASSERT_EQ_FATAL (desc->m_nkeys, 1u);
  CU_ASSERT_STREQ_FATAL (desc->m_keys[0].m_name, "_d");
  const uint32_t kof_offs = desc->m_keys[0].m_offset;
  CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[kof_offs]), DDS_OP_KOF);
  CU_ASSERT_EQ_FATAL (DDS_OP_LENGTH (desc->m_ops[kof_offs]), 1u);

  const uint32_t disc_offs = desc->m_ops[kof_offs + 1];
  CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[disc_offs]), DDS_OP_ADR);
  CU_ASSERT_EQ_FATAL (DDS_OP_TYPE (desc->m_ops[disc_offs]), DDS_OP_VAL_UNI);
  CU_ASSERT_FATAL (desc->m_ops[disc_offs] & DDS_OP_FLAG_KEY);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

static uint32_t find_union_desc_offs (const dds_topic_descriptor_t *desc)
{
  for (uint32_t n = 0; n + 3 < desc->m_nops; n++)
  {
    const uint32_t op = desc->m_ops[n];
    if (DDS_OP (op) == DDS_OP_ADR && DDS_OP_TYPE (op) == DDS_OP_VAL_UNI)
      return n;
  }
  return UINT32_MAX;
}

static void assert_member_key_flags (const uint32_t *plm, uint32_t id, uint32_t plm_flags, uint32_t adr_flags)
{
  CU_ASSERT_EQ_FATAL (DDS_OP (plm[0]), DDS_OP_PLM);
  CU_ASSERT_EQ (plm[1], id);
  CU_ASSERT_EQ (DDS_PLM_FLAGS (plm[0]), plm_flags);
  const uint32_t adr = plm[DDS_OP_ADR_PLM (plm[0])];
  CU_ASSERT_EQ_FATAL (DDS_OP (adr), DDS_OP_ADR);
  CU_ASSERT_EQ (DDS_OP_FLAGS (adr) & (DDS_OP_FLAG_KEY | DDS_OP_FLAG_MU), adr_flags);
}

CU_Test (ddsc_typebuilder, mutable_implicit_key_flags, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const dds_topic_descriptor_t *idlc = &CdrStreamMutable_newer_desc;
  const dds_entity_t topic = dds_create_topic (g_participant, idlc, "MutableImplicitKeyFlags", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_get_typeinfo (topic, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *runtime;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &runtime), DDS_RETCODE_OK);
  const dds_topic_descriptor_t *descs[] = { idlc, runtime };
  for (size_t i = 0; i < sizeof (descs) / sizeof (descs[0]); i++)
  {
    const uint32_t offs = find_union_desc_offs (descs[i]);
    CU_ASSERT_NEQ_FATAL (offs, UINT32_MAX);
    const uint32_t *choice = descs[i]->m_ops + offs;
    const uint32_t *arm_a = choice + DDS_OP_ADR_JSR (choice[3]);
    const uint32_t *arm_b = arm_a + 4;
    CU_ASSERT_EQ_FATAL (DDS_OP (arm_a[0]), DDS_OP_JEQ4);
    CU_ASSERT_EQ_FATAL (arm_a[1], 'a');
    CU_ASSERT_EQ_FATAL (DDS_OP (arm_b[0]), DDS_OP_JEQ4);
    CU_ASSERT_EQ_FATAL (arm_b[1], 'b');

    /* The ordinary member and arm 'a' share two_fields. Its base and derived
       fields become keys only through the union. */
    const uint32_t *derived = arm_a + DDS_OP_ADR_JSR (arm_a[0]);
    CU_ASSERT_EQ_FATAL (DDS_OP (derived[0]), DDS_OP_PLC);
    const uint32_t *base_plm = derived + 1;
    CU_ASSERT_EQ_FATAL (DDS_OP (base_plm[0]), DDS_OP_PLM);
    CU_ASSERT_EQ_FATAL (DDS_PLM_FLAGS (base_plm[0]), DDS_OP_FLAG_BASE);
    const uint32_t *base = base_plm + DDS_OP_ADR_PLM (base_plm[0]);
    CU_ASSERT_EQ_FATAL (DDS_OP (base[0]), DDS_OP_PLC);
    assert_member_key_flags (base + 1, 1, DDS_PLM_FLAG_IMPLICIT_KEY, DDS_OP_FLAG_KEY);
    assert_member_key_flags (base_plm + 2, 2, DDS_PLM_FLAG_IMPLICIT_KEY, DDS_OP_FLAG_KEY);

    /* Arm 'b' has a declared key and a separate must-understand field. */
    const uint32_t *declared = arm_b + DDS_OP_ADR_JSR (arm_b[0]);
    CU_ASSERT_EQ_FATAL (DDS_OP (declared[0]), DDS_OP_PLC);
    assert_member_key_flags (declared + 1, 1, 0, DDS_OP_FLAG_KEY);
    assert_member_key_flags (declared + 3, 2, 0, DDS_OP_FLAG_MU);
  }
  dds_delete_topic_descriptor (runtime);
  dds_free_typeinfo (type_info);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

static void assert_union_case_labels (const dds_topic_descriptor_t *desc, uint32_t nlabels, const uint32_t *labels)
{
  const uint32_t union_offs = find_union_desc_offs (desc);
  CU_ASSERT_NEQ_FATAL (union_offs, UINT32_MAX);
  CU_ASSERT_FATAL (desc->m_ops[union_offs] & DDS_OP_FLAG_DEF);
  CU_ASSERT_EQ_FATAL (desc->m_ops[union_offs + 2], nlabels);

  const int16_t case_jsr = DDS_OP_ADR_JSR (desc->m_ops[union_offs + 3]);
  CU_ASSERT_FATAL (case_jsr > 0);
  uint32_t case_offs = union_offs + (uint32_t) (uint16_t) case_jsr;
  for (uint32_t n = 0; n < nlabels; n++)
  {
    CU_ASSERT_LT_FATAL (case_offs + 1, desc->m_nops);
    CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[case_offs]), DDS_OP_JEQ4);
    CU_ASSERT_EQ_FATAL (desc->m_ops[case_offs + 1], labels[n]);
    case_offs += 4;
  }
}

static void assert_dynamic_type_union_case_labels (dds_dynamic_type_t *dtype, uint32_t nlabels, const uint32_t *labels)
{
  dds_typeinfo_t *type_info;
  dds_return_t ret = dds_dynamic_type_register (dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  assert_union_case_labels (desc, nlabels, labels);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
}

CU_Test(ddsc_typebuilder, union_default_case_last, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "default_case_last_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_PRIM (DDS_DYNAMIC_INT32, "d"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  assert_dynamic_type_union_case_labels (&dtype, 2, (uint32_t[]) { 1, 0 });
  dds_dynamic_type_unref (&dtype);

  dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "default_explicit_case_last_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_LABELS_PRIM (DDS_DYNAMIC_INT32, "d", 1, ((int32_t[]) { 10 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  assert_dynamic_type_union_case_labels (&dtype, 3, (uint32_t[]) { 10, 1, 0 });
  dds_dynamic_type_unref (&dtype);
}

CU_Test(ddsc_typebuilder, union_default_label_key, .init = typebuilder_init, .fini = typebuilder_fini)
{
  const dds_entity_t topic = dds_create_topic (g_participant, &TypeBuilderTypes_t86_desc, "UnionDefaultLabelKey", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_get_typeinfo (topic, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *runtime;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &runtime), DDS_RETCODE_OK);

  static const struct {
    TypeBuilderTypes_t86 sample;
    uint8_t key[5];
    size_t size;
  } cases[] = {
    { { .choice = { ._d = 'a', ._u.four = {1,2,3,4} } }, { 'a',1,2,3,4 }, 5 },
    { { .choice = { ._d = 'a', ._u.four = {1,2,3,5} } }, { 'a',1,2,3,5 }, 5 },
    { { .choice = { ._d = 'c', ._u.four = {5,6,7,8} } }, { 'c',5,6,7,8 }, 5 },
    { { .choice = { ._d = 'z', ._u.four = {8,7,6,5} } }, { 'z',8,7,6,5 }, 5 },
    { { .choice = { ._d = 'b', ._u.two = {9,8} } }, { 'b',9,8 }, 3 }
  };
  const dds_topic_descriptor_t *descs[] = { &TypeBuilderTypes_t86_desc, runtime };
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  for (size_t d = 0; d < sizeof (descs) / sizeof (descs[0]); d++)
  {
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, descs[d]), DDS_RETCODE_OK);
    for (size_t i = 0; i < sizeof (cases) / sizeof (cases[0]); i++)
    {
      dds_ostreamBE_t os;
      dds_ostreamBE_init (&os, a, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
      CU_ASSERT (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, (const char *) &cases[i].sample, &desc));
      CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, cases[i].key, cases[i].size);
      dds_ostreamBE_fini (&os, a);
    }
    dds_cdrstream_desc_fini (&desc, a);
  }
  dds_delete_topic_descriptor (runtime);
  dds_free_typeinfo (type_info);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

CU_Test(ddsc_typebuilder, union_wchar_discriminator_key, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "wchar_disc_key_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_CHAR16)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 'a' })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dtype, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (desc->m_nkeys, 1u);
  CU_ASSERT_STREQ (desc->m_keys[0].m_name, "_d");
  dds_delete_topic_descriptor (desc);

  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

CU_Test(ddsc_typebuilder, union_wchar_discriminator_data, .init = typebuilder_init, .fini = typebuilder_fini)
{
  char name[100];
  create_unique_topic_name ("ddsc_typebuilder_wchar_disc", name, sizeof (name));
  const dds_entity_t topic = dds_create_topic (g_participant, &TypeBuilderTypes_t93_desc, name, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_SECS (1));
  dds_qset_history (qos, DDS_HISTORY_KEEP_ALL, 0);
  const dds_entity_t reader = dds_create_reader (g_participant, topic, qos, NULL);
  const dds_entity_t writer = dds_create_writer (g_participant, topic, qos, NULL);
  CU_ASSERT_GT_FATAL (reader, 0);
  CU_ASSERT_GT_FATAL (writer, 0);
  dds_delete_qos (qos);

  TypeBuilderTypes_t93_union elems[] = {
    { ._d = L'a', ._u.x = 3 },
    { ._d = L'b', ._u.y = "three" }
  };
  const TypeBuilderTypes_t93 samples[] = {
    { .k = { ._d = L'a', ._u.x = 1 }, .u = { ._d = L'b', ._u.y = "one" }, .s = { ._length = 2, ._maximum = 2, ._buffer = elems } },
    { .k = { ._d = L'z', ._u.y = 2.5 }, .u = { ._d = L'a', ._u.x = 2 } }
  };
  for (size_t i = 0; i < 2; i++)
    CU_ASSERT_EQ_FATAL (dds_write (writer, &samples[i]), DDS_RETCODE_OK);

  void *raw[2] = { NULL, NULL };
  dds_sample_info_t si[2];
  CU_ASSERT_EQ_FATAL (dds_take (reader, raw, si, 2, 2), 2);
  for (size_t i = 0; i < 2; i++)
  {
    const TypeBuilderTypes_t93 *s = raw[i];
    const TypeBuilderTypes_t93 *exp = &samples[s->k._d == L'a' ? 0 : 1];
    CU_ASSERT_EQ (s->k._d, exp->k._d);
    CU_ASSERT_EQ_FATAL (s->u._d, exp->u._d);
    if (s->u._d == L'a')
      CU_ASSERT_EQ (s->u._u.x, exp->u._u.x);
    else
      CU_ASSERT_STREQ (s->u._u.y, exp->u._u.y);
    CU_ASSERT_EQ_FATAL (s->s._length, exp->s._length);
    if (s->s._length == 2)
    {
      CU_ASSERT_EQ (s->s._buffer[0]._d, L'a');
      CU_ASSERT_EQ (s->s._buffer[0]._u.x, 3);
      CU_ASSERT_EQ (s->s._buffer[1]._d, L'b');
      CU_ASSERT_STREQ (s->s._buffer[1]._u.y, "three");
    }
  }
  CU_ASSERT_EQ (dds_return_loan (reader, raw, 2), DDS_RETCODE_OK);

  // the key is the discriminator of 'k' only
  const TypeBuilderTypes_t93 key = { .k = { ._d = L'z' } };
  const dds_instance_handle_t ih = dds_lookup_instance (reader, &key);
  CU_ASSERT_NEQ (ih, DDS_HANDLE_NIL);
  TypeBuilderTypes_t93 found = { .k = { ._d = 0 } };
  CU_ASSERT_EQ_FATAL (dds_instance_get_key (reader, ih, &found), DDS_RETCODE_OK);
  CU_ASSERT_EQ (found.k._d, L'z');
  CU_ASSERT_EQ (dds_delete (writer), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (reader), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
}

static void assert_mutable_union_case_member_ids (const dds_topic_descriptor_t *desc, uint32_t n_cases, const uint32_t *member_ids)
{
  uint32_t union_offs = UINT32_MAX;
  for (uint32_t n = 0; n + 3 < desc->m_nops; n++)
  {
    const uint32_t op = desc->m_ops[n];
    if (DDS_OP (op) == DDS_OP_PLC &&
        DDS_OP (desc->m_ops[n + 1]) == DDS_OP_ADR &&
        DDS_OP_TYPE (desc->m_ops[n + 1]) == DDS_OP_VAL_UNI)
    {
      union_offs = n + 1;
      break;
    }
  }
  CU_ASSERT_NEQ_FATAL (union_offs, UINT32_MAX);
  CU_ASSERT_EQ_FATAL (desc->m_ops[union_offs + 2], n_cases);

  const int16_t case_jsr = DDS_OP_ADR_JSR (desc->m_ops[union_offs + 3]);
  CU_ASSERT_FATAL (case_jsr > 0);
  const uint32_t case_jsr_offs = (uint32_t) (uint16_t) case_jsr;
  const uint32_t first_case_offs = union_offs + case_jsr_offs;
  for (uint32_t c = 0; c < n_cases; c++)
  {
    const uint32_t case_offs = first_case_offs + 4u * c;
    CU_ASSERT_LT_FATAL (case_offs, desc->m_nops);
    CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[case_offs]), DDS_OP_JEQ4);

    bool found_mid = false;
    for (uint32_t n = 0; n + 1 < desc->m_nops; n++)
    {
      const uint32_t op = desc->m_ops[n];
      if (DDS_OP (op) == DDS_OP_MID && (op & DDS_MID_OFFSET_MASK) == case_offs)
      {
        CU_ASSERT_EQ_FATAL (desc->m_ops[n + 1], member_ids[c]);
        found_mid = true;
        break;
      }
    }
    CU_ASSERT_FATAL (found_mid);
  }
}

CU_Test(ddsc_typebuilder, mutable_union_descriptor, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "mutable_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_set_extensibility (&dtype, DDS_DYNAMIC_TYPE_EXT_MUTABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM (DDS_DYNAMIC_INT32, "u1", 77u, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dtype, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  enum dds_cdr_type_extensibility ext;
  CU_ASSERT_FATAL (dds_stream_extensibility (desc->m_ops, &ext));
  CU_ASSERT_EQ_FATAL (ext, DDS_CDR_TYPE_EXT_MUTABLE);
  CU_ASSERT_FATAL (dds_stream_data_types (desc->m_ops) & DDS_DATA_TYPE_DEFAULTS_TO_XCDR2);
  CU_ASSERT_FATAL (dds_stream_data_types (desc->m_ops) & DDS_DATA_TYPE_CONTAINS_KEY);

  const uint32_t member_ids[] = { 77u };
  assert_mutable_union_case_member_ids (desc, 1u, member_ids);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

CU_Test(ddsc_typebuilder, mutable_union_multi_label_member_ids, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dtype = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "mutable_union_multi_label",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_set_extensibility (&dtype, DDS_DYNAMIC_TYPE_EXT_MUTABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_LABELS_ID_PRIM (DDS_DYNAMIC_INT32, "u1", 77u, 2, ((int32_t[]) { 1, 2 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dtype,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM (DDS_DYNAMIC_INT16, "u2", 88u, 1, ((int32_t[]) { 3 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  const uint32_t member_ids[] = { 77u, 77u, 88u, 77u };
  assert_mutable_union_case_member_ids (desc, 4u, member_ids);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dtype);
}

CU_Test(ddsc_typebuilder, nested_mutable_union_descriptor, .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dunion = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "nested_mutable_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dunion.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_set_extensibility (&dunion, DDS_DYNAMIC_TYPE_EXT_MUTABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM (DDS_DYNAMIC_INT32, "u1", 77u, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dstruct = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE,
    .name = "nested_mutable_union_struct"
  });
  CU_ASSERT_EQ_FATAL (dstruct.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER (dunion, "u"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dstruct, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  const uint32_t member_ids[] = { 77u };
  assert_mutable_union_case_member_ids (desc, 1u, member_ids);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dstruct);
}

CU_TheoryDataPoints (ddsc_typebuilder, union_member_key) = {
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool disc_is_key), ddsc_typebuilder, union_member_key,
    .init = typebuilder_init, .fini = typebuilder_fini)
{
  dds_dynamic_type_t dunion = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "disc_key_union",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_INT32)
  });
  CU_ASSERT_EQ_FATAL (dunion.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_PRIM (DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  if (disc_is_key)
    CU_ASSERT_EQ_FATAL (dds_dynamic_member_set_key (&dunion, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, true), DDS_RETCODE_OK);

  dds_dynamic_type_t dstruct = dds_dynamic_type_create (g_participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE,
    .name = "disc_key_struct"
  });
  CU_ASSERT_EQ_FATAL (dstruct.ret, DDS_RETCODE_OK);

  ret = dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER (dunion, "u"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dstruct, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dstruct, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, g_participant, type_info, 0, &desc);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  CU_ASSERT_EQ_FATAL (desc->m_nkeys, 1u);
  CU_ASSERT_STREQ_FATAL (desc->m_keys[0].m_name, disc_is_key ? "u._d" : "u");
  const uint32_t kof_offs = desc->m_keys[0].m_offset;
  CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[kof_offs]), DDS_OP_KOF);
  CU_ASSERT_EQ_FATAL (DDS_OP_LENGTH (desc->m_ops[kof_offs]), 2u);

  const uint32_t member_offs = desc->m_ops[kof_offs + 1];
  CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[member_offs]), DDS_OP_ADR);
  CU_ASSERT_EQ_FATAL (DDS_OP_TYPE (desc->m_ops[member_offs]), DDS_OP_VAL_EXT);
  CU_ASSERT_FATAL (desc->m_ops[member_offs] & DDS_OP_FLAG_KEY);

  const int16_t member_jsr = DDS_OP_ADR_JSR (desc->m_ops[member_offs + 2]);
  CU_ASSERT_FATAL (member_jsr >= 0);
  const uint32_t member_jsr_offs = (uint32_t) (uint16_t) member_jsr;
  const uint32_t disc_offs = member_offs + member_jsr_offs + desc->m_ops[kof_offs + 2];
  CU_ASSERT_EQ_FATAL (DDS_OP (desc->m_ops[disc_offs]), DDS_OP_ADR);
  CU_ASSERT_EQ_FATAL (DDS_OP_TYPE (desc->m_ops[disc_offs]), DDS_OP_VAL_UNI);
  CU_ASSERT_EQ (!!(desc->m_ops[disc_offs] & DDS_OP_FLAG_KEY), disc_is_key);
  /* A scalar arm needs no member-ID table after the two-part key path. */
  CU_ASSERT_EQ (desc->m_nops, kof_offs + 3);

  dds_delete_topic_descriptor (desc);
  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dstruct);
}
