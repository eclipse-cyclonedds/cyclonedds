// Copyright(c) 2023 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdlib.h>
#include "CUnit/Theory.h"
#include "dds/dds.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/md5.h"
#include "dds/ddsrt/threads.h"
#include "dds/ddsi/ddsi_typelib.h"
#include "ddsi__dynamic_type.h"
#include "ddsi__typelib.h"
#include "ddsi__typewrap.h"
#include "ddsi__xt_impl.h"
#include "test_util.h"
#include "Space.h"
#include "DynamicTypeTypes.h"

/* Run in isolation so we can check the type library state in the test. */
#define DDS_CONFIG "<Discovery><Tag>ddsc_dynamic_type_${CYCLONEDDS_PID}</Tag></Discovery>"

static dds_entity_t domain = 0, participant = 0;

static void dynamic_type_init(void)
{
  char *config = test_config_from_env (DDS_CONFIG, 0);
  domain = dds_create_domain (0, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (domain, 0);
  participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant, 0);
}

static void dynamic_type_no_recursive_init(void)
{
  char *config = test_config_from_env (DDS_CONFIG ",<Compatibility><AllowRecursiveTypes>false</AllowRecursiveTypes></Compatibility>", 0);
  domain = dds_create_domain (0, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (domain, 0);
  participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant, 0);
}

static void dynamic_type_fini(void)
{
  dds_return_t ret = dds_delete (participant);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_delete (domain);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
}

static void do_test (dds_dynamic_type_t *dtype)
{
  dds_return_t ret;
  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *descriptor;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, participant, type_info, 0, &descriptor);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  char topic_name[100];
  create_unique_topic_name ("ddsc_dynamic_type", topic_name, sizeof (topic_name));
  dds_entity_t topic = dds_create_topic (participant, descriptor, topic_name, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (topic, 0);

  dds_free_typeinfo (type_info);
  dds_delete_topic_descriptor (descriptor);
  dds_dynamic_type_unref (dtype);
}

CU_Test (ddsc_dynamic_type, basic, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant,
    (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_struct" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));
  do_test (&dstruct);
}

CU_Test (ddsc_dynamic_type, entity_kinds, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  char name[100];
  dds_entity_t publisher = dds_create_publisher (participant, NULL, NULL);
  dds_entity_t topic = dds_create_topic (participant, &Space_Type1_desc, create_unique_topic_name("ddsc_dynamic_type_test", name, sizeof name), NULL, NULL);

  const struct {
    dds_entity_t entity;
    dds_return_t ret;
  } tests[] = {
    { DDS_CYCLONEDDS_HANDLE, DDS_RETCODE_BAD_PARAMETER },
    { domain, DDS_RETCODE_OK },
    { participant, DDS_RETCODE_OK },
    { publisher, DDS_RETCODE_OK },
    { topic, DDS_RETCODE_OK }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_dynamic_type_t dstruct = dds_dynamic_type_create (tests[i].entity,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_struct" });
    CU_ASSERT_EQ_FATAL (dstruct.ret, tests[i].ret);
    if (tests[i].ret == DDS_RETCODE_OK)
    {
      dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));
      do_test (&dstruct);
    }
  }
}

static struct ddsi_type * get_ddsi_type (dds_dynamic_type_t *dtype)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  dds_typeinfo_t *type_info;
  dds_return_t ret = dds_dynamic_type_register (dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  const ddsi_typeid_t *type_id = ddsi_typeinfo_complete_typeid (type_info);
  struct ddsi_type *type = ddsi_type_lookup (gv, type_id);
  CU_ASSERT_NEQ_FATAL (type, NULL);
  dds_free_typeinfo (type_info);
  return type;
}

/* Copy of the DDS_DYNAMIC_TYPE_SPEC_PRIM macro, without the explicit cast because
   that causes a build error on MSVC when used in a designated initializer. */
#define TYPE_SPEC_PRIM_NC(p) { .kind = DDS_DYNAMIC_TYPE_KIND_PRIMITIVE, .type.primitive = (p) }

typedef void (*type_init_fn) (dds_dynamic_type_t *);

static void tcr_init_enum (dds_dynamic_type_t *dtype) { dds_dynamic_type_add_enum_literal (dtype, "V1", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false); }
static void tcr_init_bitmask (dds_dynamic_type_t *dtype) { dds_dynamic_type_add_bitmask_field (dtype, "B1", DDS_DYNAMIC_BITMASK_POSITION_AUTO); }
static void tcr_init_struct (dds_dynamic_type_t *dtype) { dds_dynamic_type_add_member (dtype, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_INT32, "s1")); }
static void tcr_init_union (dds_dynamic_type_t *dtype) { dds_dynamic_type_add_member (dtype, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "u1", 1, ((int32_t[]) { 1 }))); }

CU_Test (ddsc_dynamic_type, type_create, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  static const uint32_t bounds[] = { 10 };
  static const struct {
    dds_dynamic_type_descriptor_t desc;
    dds_return_t ret;
    DDS_XTypes_TypeKind xt_type_kind;
    type_init_fn init_fn;
  } tests[] = {
    { { .kind = DDS_DYNAMIC_NONE, .name = "t" }, DDS_RETCODE_BAD_PARAMETER, DDS_XTypes_TK_NONE, NULL },
    { { .kind = DDS_DYNAMIC_BOOLEAN, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_BOOLEAN, NULL },
    { { .kind = DDS_DYNAMIC_BYTE, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_BYTE, NULL },
    { { .kind = DDS_DYNAMIC_INT16, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_INT16, NULL },
    { { .kind = DDS_DYNAMIC_INT32, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_INT32, NULL },
    { { .kind = DDS_DYNAMIC_INT64, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_INT64, NULL },
    { { .kind = DDS_DYNAMIC_UINT16, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_UINT16, NULL },
    { { .kind = DDS_DYNAMIC_UINT32, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_UINT32, NULL },
    { { .kind = DDS_DYNAMIC_UINT64, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_UINT64, NULL },
    { { .kind = DDS_DYNAMIC_FLOAT32, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_FLOAT32, NULL },
    { { .kind = DDS_DYNAMIC_FLOAT64, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_FLOAT64, NULL },
    { { .kind = DDS_DYNAMIC_FLOAT128, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_FLOAT128, NULL },
    { { .kind = DDS_DYNAMIC_INT8, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_INT8, NULL },
    { { .kind = DDS_DYNAMIC_UINT8, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_UINT8, NULL },
    { { .kind = DDS_DYNAMIC_CHAR8, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_CHAR8, NULL },
    { { .kind = DDS_DYNAMIC_CHAR16, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_CHAR16, NULL },
    { { .kind = DDS_DYNAMIC_STRING8, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_STRING8, NULL },
    { { .kind = DDS_DYNAMIC_STRING16, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_STRING16, NULL },
    { { .kind = DDS_DYNAMIC_ENUMERATION, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_ENUM, tcr_init_enum },
    { { .kind = DDS_DYNAMIC_BITMASK, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_BITMASK, tcr_init_bitmask },
    { { .kind = DDS_DYNAMIC_ALIAS, .name = "t", .base_type = TYPE_SPEC_PRIM_NC(DDS_DYNAMIC_INT32) }, DDS_RETCODE_OK, DDS_XTypes_TK_ALIAS, NULL },
    { { .kind = DDS_DYNAMIC_ARRAY, .name = "t", .element_type = TYPE_SPEC_PRIM_NC(DDS_DYNAMIC_INT32), .bounds = bounds, .num_bounds = 1 }, DDS_RETCODE_OK, DDS_XTypes_TK_ARRAY, NULL },
    { { .kind = DDS_DYNAMIC_SEQUENCE, .name = "t", .element_type = TYPE_SPEC_PRIM_NC(DDS_DYNAMIC_INT32) }, DDS_RETCODE_OK, DDS_XTypes_TK_SEQUENCE, NULL },
    { { .kind = DDS_DYNAMIC_MAP, .name = "t" }, DDS_RETCODE_UNSUPPORTED, DDS_XTypes_TK_NONE, NULL },
    { { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" }, DDS_RETCODE_OK, DDS_XTypes_TK_STRUCTURE, tcr_init_struct },
    { { .kind = DDS_DYNAMIC_UNION, .name = "t", .discriminator_type = TYPE_SPEC_PRIM_NC(DDS_DYNAMIC_INT32) }, DDS_RETCODE_OK, DDS_XTypes_TK_UNION, tcr_init_union },
    { { .kind = DDS_DYNAMIC_BITSET, .name = "t" }, DDS_RETCODE_UNSUPPORTED, DDS_XTypes_TK_NONE, NULL }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_dynamic_type_t dtype = dds_dynamic_type_create (participant, tests[i].desc);
    tprintf("create type kind %u, return code %d\n", tests[i].desc.kind, dtype.ret);
    CU_ASSERT_EQ_FATAL (dtype.ret, tests[i].ret);
    if (tests[i].ret == DDS_RETCODE_OK)
    {
      dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });

      // add primitive type using macro
      if (tests[i].desc.kind <= DDS_DYNAMIC_CHAR16)
        dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(tests[i].desc.kind, "mp"));

      // add elements for types that need at least one
      if (tests[i].init_fn != NULL)
        tests[i].init_fn (&dtype);

      // add member, also re-add for primitives
      dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dtype, "m"));

      // check that member(s) have expected type
      struct ddsi_type *type = get_ddsi_type (&dstruct);
      CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[0].type->xt._d, tests[i].xt_type_kind);
      if (tests[i].desc.kind <= DDS_DYNAMIC_CHAR16)
        CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[1].type->xt._d, tests[i].xt_type_kind);
      dds_dynamic_type_unref (&dstruct);
    }
  }
}

CU_Test (ddsc_dynamic_type, struct_member_id, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct;

  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_set_autoid (&dstruct, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_ID_PRIM(DDS_DYNAMIC_UINT16, "m2", 123));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_ID_PRIM(DDS_DYNAMIC_UINT16, "m2a", 0x0f000000u));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m3"));
  dds_dynamic_type_add_member (&dstruct, ((dds_dynamic_member_descriptor_t) {
      .type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_UINT16),
      .name = "m0",
      .id = DDS_DYNAMIC_MEMBER_ID_AUTO,
      .index = DDS_DYNAMIC_MEMBER_INDEX_START
  }));

  struct ddsi_type *type = get_ddsi_type (&dstruct);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.length, 5);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[0].id, ddsi_dynamic_type_member_hashid ("m0"));
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[1].id, ddsi_dynamic_type_member_hashid ("m1"));
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[2].id, 123);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[3].id, 0x0f000000u);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[4].id, ddsi_dynamic_type_member_hashid ("m3"));

  dds_dynamic_type_unref (&dstruct);
}

CU_Test (ddsc_dynamic_type, inherited_sequential_member_id, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t base = dds_dynamic_type_create (participant,
    (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "Base" });
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&base, DDS_DYNAMIC_MEMBER_ID_PRIM (DDS_DYNAMIC_UINT32, "a", 7)), DDS_RETCODE_OK);

  dds_dynamic_type_t middle = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE, .name = "Middle", .base_type = DDS_DYNAMIC_TYPE_SPEC (base)
  });
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&middle, DDS_DYNAMIC_MEMBER_ID_PRIM (DDS_DYNAMIC_UINT32, "b", 2)), DDS_RETCODE_OK);
  dds_dynamic_type_t alias = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_ALIAS, .name = "Alias", .base_type = DDS_DYNAMIC_TYPE_SPEC (middle)
  });
  dds_dynamic_type_t derived = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_STRUCTURE, .name = "Derived", .base_type = DDS_DYNAMIC_TYPE_SPEC (alias)
  });
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&derived, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT32, "c")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&derived, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT32, "d")), DDS_RETCODE_OK);
  /* In declaration order, the member before this insertion is Middle.b. */
  dds_dynamic_member_descriptor_t first = DDS_DYNAMIC_MEMBER_ID_PRIM (DDS_DYNAMIC_UINT32, "first", DDS_DYNAMIC_MEMBER_ID_SEQUENTIAL);
  first.index = DDS_DYNAMIC_MEMBER_INDEX_START;
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&derived, first), DDS_RETCODE_OK);

  const struct ddsi_type *type = get_ddsi_type (&derived);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.length, 3);
  CU_ASSERT_EQ (type->xt._u.structure.members.seq[0].id, 3);
  CU_ASSERT_EQ (type->xt._u.structure.members.seq[1].id, 8);
  CU_ASSERT_EQ (type->xt._u.structure.members.seq[2].id, 9);
  dds_dynamic_type_unref (&derived);
}

CU_Test (ddsc_dynamic_type, extensibility_invalid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_return_t ret;

  // Type parameter NULL
  ret = dds_dynamic_type_set_extensibility (NULL, DDS_DYNAMIC_TYPE_EXT_APPENDABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);

  // Invalid type
  dds_dynamic_type_t dbool = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BOOLEAN });
  ret = dds_dynamic_type_set_extensibility (&dbool, DDS_DYNAMIC_TYPE_EXT_FINAL);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dbool);

  // Invalid extensibility value
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  union { enum dds_dynamic_type_extensibility dte; int i; } invalid_dte = { .i = 99 };
  ret = dds_dynamic_type_set_extensibility (&dstruct, invalid_dte.dte);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);

  // Type may not have members
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));
  ret = dds_dynamic_type_set_extensibility (&dstruct, DDS_DYNAMIC_TYPE_EXT_APPENDABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_PRECONDITION_NOT_MET);
  dds_dynamic_type_unref (&dstruct);

  // Type must be in constructing state
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));
  (void) get_ddsi_type (&dstruct);
  ret = dds_dynamic_type_set_extensibility (&dstruct, DDS_DYNAMIC_TYPE_EXT_APPENDABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_PRECONDITION_NOT_MET);
  dds_dynamic_type_unref (&dstruct);
}

CU_Test (ddsc_dynamic_type, extensibility_valid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  static const struct {
    bool default_ext;
    enum dds_dynamic_type_extensibility dyn_ext;
    uint16_t xt_ext;
  } tests[] = {
    { true, 0, DDS_XTypes_IS_FINAL },
    { false, DDS_DYNAMIC_TYPE_EXT_FINAL, DDS_XTypes_IS_FINAL },
    { false, DDS_DYNAMIC_TYPE_EXT_APPENDABLE, DDS_XTypes_IS_APPENDABLE },
    { false, DDS_DYNAMIC_TYPE_EXT_MUTABLE, DDS_XTypes_IS_MUTABLE }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
    if (!tests[i].default_ext)
      dds_dynamic_type_set_extensibility (&dstruct, tests[i].dyn_ext);
    dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));

    struct ddsi_type *type = get_ddsi_type (&dstruct);
    uint16_t exp_xt_ext = tests[i].default_ext ? DDS_XTypes_IS_FINAL : tests[i].xt_ext;
    CU_ASSERT_NEQ_FATAL (type->xt._u.structure.flags & exp_xt_ext, 0);

    dds_dynamic_type_unref (&dstruct);
  }
}

CU_Test (ddsc_dynamic_type, bit_bound, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_return_t ret;

  // Type parameter NULL
  ret = dds_dynamic_type_set_bit_bound (NULL, 16);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);

  // Invalid type kind
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  ret = dds_dynamic_type_set_bit_bound (NULL, 16);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);

  // Invalid bit-bound value
  dds_dynamic_type_t dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  ret = dds_dynamic_type_set_bit_bound (&dbitmask, 0);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  ret = dds_dynamic_type_set_bit_bound (&dbitmask, 65);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  ret = dds_dynamic_type_set_bit_bound (&denum, 0);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  ret = dds_dynamic_type_set_bit_bound (&denum, 33);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dbitmask);
  dds_dynamic_type_unref (&denum);

  // Type may not have members
  dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b1", 1);
  ret = dds_dynamic_type_set_bit_bound (&dbitmask, 16);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_PRECONDITION_NOT_MET);
  dds_dynamic_type_unref (&dbitmask);

  // Type must be in constructing state
  dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b1", 1);
  (void) get_ddsi_type (&dbitmask);
  ret = dds_dynamic_type_set_bit_bound (&dbitmask, 16);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_PRECONDITION_NOT_MET);
  dds_dynamic_type_unref (&dbitmask);
}

CU_Test (ddsc_dynamic_type, bitmask, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_return_t ret = dds_dynamic_type_set_bit_bound (&dbitmask, 16);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b_auto0", DDS_DYNAMIC_BITMASK_POSITION_AUTO);
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b_auto1", DDS_DYNAMIC_BITMASK_POSITION_AUTO);
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b_10", 10);
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b_5", 5);

  struct ddsi_type *type = get_ddsi_type (&dbitmask);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bit_bound, 16);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bitflags.length, 4);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bitflags.seq[0].position, 0);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bitflags.seq[1].position, 1);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bitflags.seq[2].position, 10);
  CU_ASSERT_EQ_FATAL (type->xt._u.bitmask.bitflags.seq[3].position, 5);

  dds_dynamic_type_unref (&dbitmask);
}

CU_Test (ddsc_dynamic_type, bitmask_field_invalid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  // Bitmask type NULL
  dds_return_t ret = dds_dynamic_type_add_bitmask_field (NULL, "b1", 1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);

  // Name property missing
  dds_dynamic_type_t dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  ret = dds_dynamic_type_add_bitmask_field (&dbitmask, "", 1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dbitmask);

  // Position in use
  dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_dynamic_type_add_bitmask_field (&dbitmask, "b1", 1);
  ret = dds_dynamic_type_add_bitmask_field (&dbitmask, "b2", 1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dbitmask);

  // Invalid position for bit-bound
  dbitmask = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_BITMASK, .name = "b" });
  dds_dynamic_type_set_bit_bound (&dbitmask, 2);
  ret = dds_dynamic_type_add_bitmask_field (&dbitmask, "b1", 2);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dbitmask);
}

CU_Test (ddsc_dynamic_type, enum_type, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_return_t ret = dds_dynamic_type_set_bit_bound (&denum, 32);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_add_enum_literal (&denum, "e_auto0", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  dds_dynamic_type_add_enum_literal (&denum, "e_auto1", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, true);
  dds_dynamic_type_add_enum_literal (&denum, "e_min", DDS_DYNAMIC_ENUM_LITERAL_VALUE (INT32_MIN), false);
  dds_dynamic_type_add_enum_literal (&denum, "e_2", DDS_DYNAMIC_ENUM_LITERAL_VALUE (2), false);

  struct ddsi_type *type = get_ddsi_type (&denum);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.bit_bound, 32);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.length, 4);

  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[0].value, 0);
  CU_ASSERT_FATAL (!(type->xt._u.enum_type.literals.seq[0].flags & DDS_XTypes_IS_DEFAULT));

  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[1].value, 1);
  CU_ASSERT_NEQ_FATAL (type->xt._u.enum_type.literals.seq[1].flags & DDS_XTypes_IS_DEFAULT, 0);

  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[2].value, INT32_MIN);
  CU_ASSERT_FATAL (!(type->xt._u.enum_type.literals.seq[2].flags & DDS_XTypes_IS_DEFAULT));

  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[3].value, 2);
  CU_ASSERT_FATAL (!(type->xt._u.enum_type.literals.seq[3].flags & DDS_XTypes_IS_DEFAULT));

  dds_dynamic_type_unref (&denum);
}

CU_Test (ddsc_dynamic_type, enum_literal_auto_after_negative, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_return_t ret = dds_dynamic_type_set_bit_bound (&denum, 3);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_min", DDS_DYNAMIC_ENUM_LITERAL_VALUE (-4), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_auto", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_type *type = get_ddsi_type (&denum);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.length, 2);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[0].value, -4);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[1].value, -3);

  dds_dynamic_type_unref (&denum);
}

CU_Test (ddsc_dynamic_type, enum_bit_bound_one, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_return_t ret = dds_dynamic_type_set_bit_bound (&denum, 1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_neg1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (-1), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_auto0", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_type *type = get_ddsi_type (&denum);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.bit_bound, 1);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.length, 2);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[0].value, -1);
  CU_ASSERT_EQ_FATAL (type->xt._u.enum_type.literals.seq[1].value, 0);
  dds_dynamic_type_unref (&denum);

  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_set_bit_bound (&denum, 1);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_set_bit_bound (&denum, 1);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_auto0", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_auto1", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);
}

CU_Test (ddsc_dynamic_type, enum_literal_invalid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  // Enum type NULL
  dds_return_t ret = dds_dynamic_type_add_enum_literal (NULL, "b1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);

  // Name property missing
  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  ret = dds_dynamic_type_add_enum_literal (&denum, "", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  // Value in use
  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e2", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  // Name in use
  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), false);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (2), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  // Multiple default values
  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (1), true);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e2", DDS_DYNAMIC_ENUM_LITERAL_VALUE (2), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  // Invalid value for bit-bound
  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_set_bit_bound (&denum, 2);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (4), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_set_bit_bound (&denum, 2);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e1", DDS_DYNAMIC_ENUM_LITERAL_VALUE (2), false);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&denum);

  denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "e" });
  dds_dynamic_type_set_bit_bound (&denum, 2);
  ret = dds_dynamic_type_add_enum_literal (&denum, "e_min", DDS_DYNAMIC_ENUM_LITERAL_VALUE (-2), false);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  dds_dynamic_type_unref (&denum);
}

CU_Test (ddsc_dynamic_type, struct_member_prop, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_set_autoid (&dstruct, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m2"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m3"));

  dds_return_t ret = dds_dynamic_member_set_key (&dstruct, ddsi_dynamic_type_member_hashid ("m2"), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_external (&dstruct, ddsi_dynamic_type_member_hashid ("m2"), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_hashid (&dstruct, ddsi_dynamic_type_member_hashid ("m2"), "m2_name");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  // Because of the set_hashid, from this point the member has a different id
  ret = dds_dynamic_member_set_must_understand (&dstruct, ddsi_dynamic_type_member_hashid ("m2_name"), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  // Optional and key can't be set to the same member
  ret = dds_dynamic_member_set_optional (&dstruct, ddsi_dynamic_type_member_hashid ("m3"), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_type *type = get_ddsi_type (&dstruct);
  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.length, 3);

  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[0].id, ddsi_dynamic_type_member_hashid ("m1"));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[0].flags & DDS_XTypes_IS_KEY));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[0].flags & DDS_XTypes_IS_OPTIONAL));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[0].flags & DDS_XTypes_IS_EXTERNAL));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[0].flags & DDS_XTypes_IS_MUST_UNDERSTAND));

  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[1].id, ddsi_dynamic_type_member_hashid ("m2_name"));
  CU_ASSERT_NEQ_FATAL (type->xt._u.structure.members.seq[1].flags & DDS_XTypes_IS_KEY, 0);
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[1].flags & DDS_XTypes_IS_OPTIONAL));
  CU_ASSERT_NEQ_FATAL (type->xt._u.structure.members.seq[1].flags & DDS_XTypes_IS_EXTERNAL, 0);
  CU_ASSERT_NEQ_FATAL (type->xt._u.structure.members.seq[1].flags & DDS_XTypes_IS_MUST_UNDERSTAND, 0);

  CU_ASSERT_EQ_FATAL (type->xt._u.structure.members.seq[2].id, ddsi_dynamic_type_member_hashid ("m3"));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[2].flags & DDS_XTypes_IS_KEY));
  CU_ASSERT_NEQ_FATAL (type->xt._u.structure.members.seq[2].flags & DDS_XTypes_IS_OPTIONAL, 0);
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[2].flags & DDS_XTypes_IS_EXTERNAL));
  CU_ASSERT_FATAL (!(type->xt._u.structure.members.seq[2].flags & DDS_XTypes_IS_MUST_UNDERSTAND));

  dds_dynamic_type_unref (&dstruct);
}

CU_Test (ddsc_dynamic_type, struct_member_prop_invalid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct;
  dds_return_t ret;

  // Re-used member hash-name
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_set_autoid (&dstruct, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m2"));
  ret = dds_dynamic_member_set_hashid (&dstruct, ddsi_dynamic_type_member_hashid ("m2"), "m1");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);

  // Empty member name
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  ret = dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, ""));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);

  // Non-primitive type member, re-used member id
  dds_dynamic_type_t dsubstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "s" });
  dds_dynamic_type_add_member (&dsubstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "s1"));

  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m1", 1));
  ret = dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_ID(dsubstruct, "m2", 1));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);
}

CU_Test (ddsc_dynamic_type, union_member_prop, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dunion = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "u",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32)
  });
  dds_dynamic_type_set_autoid (&dunion, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m1", 2, ((int32_t[]) { 1, 2 })));
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m2", 1, ((int32_t[]) { 5 })));
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_DEFAULT_PRIM(DDS_DYNAMIC_BOOLEAN, "md"));

  dds_return_t ret = dds_dynamic_member_set_hashid (&dunion, ddsi_dynamic_type_member_hashid ("m2"), "m2_name");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  // Because of the set_hashid, from this point the member has a different id
  ret = dds_dynamic_member_set_external (&dunion, ddsi_dynamic_type_member_hashid ("m2_name"), true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_try_construct (&dunion, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_USE_DEFAULT);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_type *type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.length, 3);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.disc_flags & (DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_TRY_CONSTRUCT2), DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT);
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.disc_flags & DDS_XTypes_IS_MUST_UNDERSTAND, 0);

  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].id, ddsi_dynamic_type_member_hashid ("m1"));
  CU_ASSERT_FATAL (!(type->xt._u.union_type.members.seq[0].flags & DDS_XTypes_IS_EXTERNAL));
  CU_ASSERT_FATAL (!(type->xt._u.union_type.members.seq[0].flags & DDS_XTypes_IS_DEFAULT));

  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[1].id, ddsi_dynamic_type_member_hashid ("m2_name"));
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.members.seq[1].flags & DDS_XTypes_IS_EXTERNAL, 0);
  CU_ASSERT_FATAL (!(type->xt._u.union_type.members.seq[1].flags & DDS_XTypes_IS_DEFAULT));

  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[2].id, ddsi_dynamic_type_member_hashid ("md"));
  CU_ASSERT_FATAL (!(type->xt._u.union_type.members.seq[2].flags & DDS_XTypes_IS_EXTERNAL));
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.members.seq[2].flags & DDS_XTypes_IS_DEFAULT, 0);

  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_UNION,
    .name = "u_default_label",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32)
  });
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_LABELS_PRIM(DDS_DYNAMIC_INT32, "md", 2, ((int32_t[]) { 10, 3 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.length, 2);
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.members.seq[0].flags & DDS_XTypes_IS_DEFAULT, 0);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].label_seq._length, 2);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].label_seq._buffer[0], 3);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].label_seq._buffer[1], 10);
  dds_dynamic_type_unref (&dunion);
}

CU_Test (ddsc_dynamic_type, union_discriminator_member_id, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  CU_ASSERT_EQ_FATAL (DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, DDS_DYNAMIC_MEMBER_ID_AUTO + 1u);
  CU_ASSERT_FATAL ((DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR & ~DDSI_DYNAMIC_TYPE_MEMBERID_MASK) != 0);

  dds_dynamic_type_descriptor_t desc = {
    .kind = DDS_DYNAMIC_UNION,
    .name = "u",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32)
  };

  dds_dynamic_type_t dunion = dds_dynamic_type_create (participant, desc);
  dds_return_t ret = dds_dynamic_member_set_try_construct (&dunion, 0, DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_USE_DEFAULT);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dunion, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m0", 0, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_try_construct (&dunion, 0, DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_TRIM);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_try_construct (&dunion, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_DISCARD);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_external (&dunion, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dunion, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_type *type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.disc_flags & (DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_TRY_CONSTRUCT2), DDS_XTypes_TRY_CONSTRUCT_DISCARD);
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.disc_flags & DDS_XTypes_IS_KEY, 0);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].flags & (DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_TRY_CONSTRUCT2), DDS_XTypes_TRY_CONSTRUCT_TRIM);
  CU_ASSERT_NEQ_FATAL (type->xt._u.union_type.members.seq[0].flags & DDS_XTypes_IS_EXTERNAL, 0);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m0", 0, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_key (&dunion, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_member_set_external (&dunion, DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_member_set_external (&dunion, 0, true);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_set_autoid (&dunion, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m0", 0, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_hashid (&dunion, 0, "m0_hash");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].id, ddsi_dynamic_type_member_hashid ("m0_hash"));
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_set_autoid (&dunion, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_member_set_hashid (&dunion, DDS_DYNAMIC_MEMBER_ID_AUTO, "m0_hash");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_member_set_try_construct (&dunion, DDS_DYNAMIC_MEMBER_ID_AUTO, DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_DISCARD);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);
}

CU_Test (ddsc_dynamic_type, union_member_id_zero, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_descriptor_t desc = {
    .kind = DDS_DYNAMIC_UNION,
    .name = "u",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32)
  };

  dds_dynamic_type_t dunion = dds_dynamic_type_create (participant, desc);
  dds_return_t ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m2", 1, ((int32_t[]) { 2 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  struct ddsi_type *type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.length, 2);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].id, 1);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[1].id, 2);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m1", 0, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m1", 0x0f000000u, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  type = get_ddsi_type (&dunion);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.length, 1);
  CU_ASSERT_EQ_FATAL (type->xt._u.union_type.members.seq[0].id, 0x0f000000u);
  dds_dynamic_type_unref (&dunion);

  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_set_extensibility (&dunion, DDS_DYNAMIC_TYPE_EXT_MUTABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_INT32, "m1", 0, 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);
}

CU_Test (ddsc_dynamic_type, union_member_prop_invalid, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dunion;
  dds_return_t ret;
  dds_dynamic_type_descriptor_t desc = {
    .kind = DDS_DYNAMIC_UNION,
    .name = "u",
    .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32)
  };

  // Existing hash name
  dunion = dds_dynamic_type_create (participant, desc);
  dds_dynamic_type_set_autoid (&dunion, DDS_DYNAMIC_TYPE_AUTOID_HASH);
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m1", 1, ((int32_t[]) { 1 })));
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m2", 1, ((int32_t[]) { 2 })));
  ret = dds_dynamic_member_set_hashid (&dunion, ddsi_dynamic_type_member_hashid ("m2"), "m1");
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Re-used label
  dunion = dds_dynamic_type_create (participant, desc);
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m1", 1, ((int32_t[]) { 1 })));
  ret = dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m2", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Multiple default
  dunion = dds_dynamic_type_create (participant, desc);
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_DEFAULT_PRIM(DDS_DYNAMIC_INT32, "m1"));
  ret = dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_DEFAULT_PRIM(DDS_DYNAMIC_INT32, "m2"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Default member with explicit labels requires a labels array
  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion, (dds_dynamic_member_descriptor_t) {
    .name = "m1",
    .type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32),
    .default_label = true,
    .num_labels = 1
  });
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Re-used label on default member
  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_LABELS_PRIM(DDS_DYNAMIC_INT32, "m1", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m2", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Duplicate labels within one member
  dunion = dds_dynamic_type_create (participant, desc);
  ret = dds_dynamic_type_add_member (&dunion,
      DDS_DYNAMIC_UNION_MEMBER_DEFAULT_LABELS_PRIM(DDS_DYNAMIC_INT32, "m1", 2, ((int32_t[]) { 1, 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);

  // Non-primitive type member, re-used label
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "m1"));

  dunion = dds_dynamic_type_create (participant, desc);
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER(dstruct, "m1", 1, ((int32_t[]) { 1 })));
  ret = dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_PRIM(DDS_DYNAMIC_INT16, "m2", 1, ((int32_t[]) { 1 })));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dunion);
}

CU_Test (ddsc_dynamic_type, no_members, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_typeinfo_t *struct_type_info;
  dds_return_t ret;

  // Struct without members
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  ret = dds_dynamic_type_register (&dstruct, &struct_type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_unref (&dstruct);

  // Struct with basetype without members
  dds_dynamic_type_t dbasestruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "b" });
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t", .base_type = DDS_DYNAMIC_TYPE_SPEC (dbasestruct) });
  CU_ASSERT_EQ_FATAL (dstruct.ret, DDS_RETCODE_OK);
  dds_dynamic_type_unref (&dstruct);

  // Struct with substruct without members
  dds_dynamic_type_t dsubstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "s" });
  dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  ret = dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dsubstruct, "m1"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_unref (&dstruct);

  // Union without members
  dds_dynamic_type_t dunion = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t)
      { .kind = DDS_DYNAMIC_UNION, .name = "u", .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32) });
  dds_typeinfo_t *type_info = struct_type_info;
  ret = dds_dynamic_type_register (&dunion, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (type_info, struct_type_info);
  dds_dynamic_type_unref (&dunion);
  dds_free_typeinfo (struct_type_info);
}

static ddsrt_thread_local const struct ddsi_type *fail_validation_type;
static ddsrt_thread_local const struct ddsi_type *wait_for_dependency;

static void *fail_dynamic_validation_malloc (size_t size)
{
  /* Target the member-ID scratch allocation in the completed definition,
     after its initial construction-time validation has already succeeded. */
  if (fail_validation_type != NULL && fail_validation_type->state == DDSI_TYPE_PARTIAL_RESOLVED &&
      (!wait_for_dependency || wait_for_dependency->state == DDSI_TYPE_RESOLVED) &&
      size == fail_validation_type->xt._u.structure.members.length * sizeof (DDS_XTypes_MemberId))
  {
    fail_validation_type = NULL;
    return NULL;
  }
  return malloc (size);
}

static void dynamic_validation_retry_init (void)
{
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) { .malloc = fail_dynamic_validation_malloc });
  dynamic_type_init ();
}

static void dynamic_validation_retry_fini (void)
{
  fail_validation_type = NULL;
  wait_for_dependency = NULL;
  dynamic_type_fini ();
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) { 0 });
}

static void create_validation_retry_types (dds_dynamic_type_t *root, dds_dynamic_type_t *child)
{
  *child = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "RetryChild" });
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (child, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_INT32, "a")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (child, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_INT32, "b")), DDS_RETCODE_OK);
  *root = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "RetryParent" });
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (root, DDS_DYNAMIC_MEMBER(dds_dynamic_type_ref (child), "nested")), DDS_RETCODE_OK);
}

CU_TheoryDataPoints (ddsc_dynamic_type, register_validation_retry) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool fail_child, bool fresh), ddsc_dynamic_type, register_validation_retry,
    .init = dynamic_validation_retry_init, .fini = dynamic_validation_retry_fini)
{
  dds_dynamic_type_t root, child;
  create_validation_retry_types (&root, &child);
  dds_dynamic_type_t first = dds_dynamic_type_ref (&root);
  fail_validation_type = fail_child ? child.x[0] : root.x[0];
  dds_typeinfo_t *ti = NULL;
  const dds_return_t ret = dds_dynamic_type_register (&first, &ti);
  const bool failed = fail_validation_type == NULL;
  fail_validation_type = NULL;
  CU_ASSERT (failed);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OUT_OF_RESOURCES);
  CU_ASSERT_EQ (ti, NULL);

  /* Keep the failed graph alive. Both an independent description and a kept
     handle must retry validation of its canonical root and dependencies. */
  dds_dynamic_type_t next, next_child;
  if (fresh)
    create_validation_retry_types (&next, &next_child);
  else
    next = dds_dynamic_type_ref (&root);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (&next, &ti), DDS_RETCODE_OK);
  CU_ASSERT_NEQ (ti, NULL);
  struct ddsi_domaingv *gv = get_domaingv (participant);
  CU_ASSERT (ddsi_type_resolved (gv, root.x[0], DDSI_TYPE_INCLUDE_DEPS));
  CU_ASSERT (ddsi_type_resolved (gv, child.x[0], DDSI_TYPE_INCLUDE_DEPS));
  dds_free_typeinfo (ti);
  dds_dynamic_type_unref (&next);
  if (fresh)
    dds_dynamic_type_unref (&next_child);
  dds_dynamic_type_unref (&first);
  dds_dynamic_type_unref (&child);
  dds_dynamic_type_unref (&root);
}

CU_Test (ddsc_dynamic_type, register_partial_definition, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t root, child;
  create_validation_retry_types (&root, &child);
  struct ddsi_domaingv *gv = get_domaingv (participant);
  const struct ddsi_type *constructed = root.x[0];
  struct DDS_XTypes_TypeObject obj;
  ddsi_xt_get_typeobject_kind_impl (&constructed->xt, &obj, DDSI_TYPEID_KIND_COMPLETE);
  ddsi_typeid_t id;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&obj, &id), DDS_RETCODE_OK);

  /* Install only the parent's TypeObject, as can happen during type lookup. */
  struct ddsi_type *known;
  ddsrt_mutex_lock (&gv->typelib_lock);
  dds_return_t ret = ddsi_type_ref_id_locked (gv, &known, &id);
  if (ret == DDS_RETCODE_OK)
    ret = ddsi_type_add_typeobj (gv, known, &obj);
  ddsrt_mutex_unlock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT (!ddsi_type_resolved (gv, known, DDSI_TYPE_INCLUDE_DEPS));
  dds_typeinfo_t *ti;
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (&root, &ti), DDS_RETCODE_OK);
  CU_ASSERT_EQ (root.x[0], known);
  CU_ASSERT (ddsi_type_resolved (gv, known, DDSI_TYPE_INCLUDE_DEPS));

  ddsi_typeid_fini (&id);
  ddsi_typeobj_fini_impl (&obj);
  dds_free_typeinfo (ti);
  dds_dynamic_type_unref (&root);
  dds_dynamic_type_unref (&child);
  ddsi_type_unref (gv, known);
}

CU_Test (ddsc_dynamic_type, register_minimal_validation_retry, .init = dynamic_validation_retry_init, .fini = dynamic_validation_retry_fini)
{
  dds_dynamic_type_t root, child;
  create_validation_retry_types (&root, &child);
  struct ddsi_domaingv *gv = get_domaingv (participant);
  ddsi_typeid_t parent_id, child_id;
  ddsi_xt_get_typeid_impl (&((struct ddsi_type *) root.x[0])->xt, &parent_id.x, DDSI_TYPEID_KIND_MINIMAL);
  ddsi_xt_get_typeid_impl (&((struct ddsi_type *) child.x[0])->xt, &child_id.x, DDSI_TYPEID_KIND_MINIMAL);
  struct ddsi_type *minimal, *minimal_child = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  dds_return_t ret = ddsi_type_ref_id_locked (gv, &minimal, &parent_id);
  if (ret == DDS_RETCODE_OK)
    ret = ddsi_type_ref_id_locked (gv, &minimal_child, &child_id);
  ddsrt_mutex_unlock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  /* Generating TypeInformation installs the minimal dependencies after the
     root. Fail its final validation when the child's definition arrives. */
  wait_for_dependency = minimal_child;
  fail_validation_type = minimal;
  dds_typeinfo_t *ti = NULL;
  ret = dds_dynamic_type_register (&root, &ti);
  const bool failed = fail_validation_type == NULL;
  fail_validation_type = NULL;
  wait_for_dependency = NULL;
  CU_ASSERT (failed);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (root.x[1], minimal);
  CU_ASSERT (ddsi_type_resolved (gv, minimal, DDSI_TYPE_INCLUDE_DEPS));
  dds_free_typeinfo (ti);
  ddsi_typeid_fini (&parent_id);
  ddsi_typeid_fini (&child_id);
  ddsi_type_unref (gv, minimal);
  ddsi_type_unref (gv, minimal_child);
  dds_dynamic_type_unref (&root);
  dds_dynamic_type_unref (&child);
}

CU_Test (ddsc_dynamic_type, register_null_output, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant,
    (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "t" });
  CU_ASSERT_EQ_FATAL (dstruct.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_dynamic_type_register (&dstruct, NULL), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (dstruct.ret, DDS_RETCODE_BAD_PARAMETER);
  dds_dynamic_type_unref (&dstruct);
}

#ifdef DDS_HAS_TYPE_DISCOVERY
static void create_type_topic_wr (dds_entity_t pp, const char *topic_name, ddsi_typeid_t **type_id)
{
  dds_dynamic_type_t dsubstruct = dds_dynamic_type_create (pp, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_substruct" });
  dds_dynamic_type_add_member (&dsubstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "submember_uint32"));

  dds_dynamic_type_t dstruct = dds_dynamic_type_create (pp, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_struct" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT16, "member_uint16"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dsubstruct, "member_struct"));

  dds_typeinfo_t *type_info;
  dds_return_t ret = dds_dynamic_type_register (&dstruct, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *descriptor;
  ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, pp, type_info, 0, &descriptor);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_entity_t topic = dds_create_topic (pp, descriptor, topic_name, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (topic, 0);
  dds_entity_t writer = dds_create_writer (pp, topic, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (writer, 0);

  *type_id = ddsi_typeid_dup (ddsi_typeinfo_complete_typeid (type_info));
  dds_free_typeinfo (type_info);
  dds_delete_topic_descriptor (descriptor);
  dds_dynamic_type_unref (&dstruct);
}
#endif /* DDS_HAS_TYPE_DISCOVERY */

CU_Test (ddsc_dynamic_type, existing, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
#ifdef DDS_HAS_TYPE_DISCOVERY
  dds_return_t ret;
  char topic_name[100];
  create_unique_topic_name ("ddsc_dynamic_type", topic_name, sizeof (topic_name));

  // Create participant2 with writer
  char *config = test_config_from_env (DDS_CONFIG ",<Discovery><ExternalDomainId>0</ExternalDomainId></Discovery>", 1);
  dds_entity_t domain2 = dds_create_domain (1, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (domain2, 0);
  dds_entity_t participant2 = dds_create_participant (1, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant2, 0);

  ddsi_typeid_t *type_id, *type_id2;
  create_type_topic_wr (participant2, topic_name, &type_id2);

  // Read DCPS Publication and find participant2 writer
  dds_entity_t pub_rd = dds_create_reader (participant, DDS_BUILTIN_TOPIC_DCPSPUBLICATION, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (pub_rd, 0);
  ret = dds_set_status_mask (pub_rd, DDS_DATA_AVAILABLE_STATUS);
  CU_ASSERT_EQ_FATAL (ret, 0);
  dds_entity_t ws = dds_create_waitset (participant);
  CU_ASSERT_GEQ_FATAL (ws, 0);
  ret = dds_waitset_attach (ws, pub_rd, 0);
  CU_ASSERT_EQ_FATAL (ret, 0);

  bool done = false;
  while (!done)
  {
    ret = dds_waitset_wait (ws, NULL, 0, DDS_INFINITY);
    CU_ASSERT_GEQ_FATAL (ret, 0);

    void *samples[1];
    dds_sample_info_t si;
    samples[0] = NULL;
    while (!done && dds_take (pub_rd, samples, &si, 1, 1) == 1)
    {
      const dds_builtintopic_endpoint_t *sample = samples[0];
      done = si.valid_data && si.instance_state == DDS_ALIVE_INSTANCE_STATE && !strcmp (sample->topic_name, topic_name);
    }
    dds_return_loan (pub_rd, samples, 1);
  }

  /* Now that we have discovered the writer from participant2, its types should be
     in the type library in unresolved state (in participant 1 context!). */
  struct ddsi_type *type, *type2;
  struct ddsi_domaingv *gv = get_domaingv (participant);
  type2 = ddsi_type_lookup_locked (gv, type_id2);
  CU_ASSERT_NEQ_FATAL (type2, NULL);
  bool resolved = ddsi_type_resolved_locked (gv, type2, DDSI_TYPE_IGNORE_DEPS);
  CU_ASSERT_FATAL (!resolved);

  /* Create the same type for a local writer and confirm that the type
     id is the same and the type is resolved. */
  create_type_topic_wr (participant, topic_name, &type_id);
  CU_ASSERT_EQ_FATAL (ddsi_typeid_compare (type_id, type_id2), 0);
  type = ddsi_type_lookup_locked (gv, type_id);
  CU_ASSERT_NEQ_FATAL (type, NULL);
  resolved = ddsi_type_resolved_locked (gv, type, DDSI_TYPE_IGNORE_DEPS);
  CU_ASSERT_FATAL (resolved);

  // Clean-up
  ddsi_typeid_fini (type_id);
  ddsrt_free (type_id);
  ddsi_typeid_fini (type_id2);
  ddsrt_free (type_id2);

  dds_delete (domain2);
#endif /* DDS_HAS_TYPE_DISCOVERY */
}

CU_Test (ddsc_dynamic_type, existing_constructing, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_struct" });
  dds_dynamic_type_add_member (&dstruct1, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));

  dds_dynamic_type_t dstruct2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_struct" });
  dds_dynamic_type_add_member (&dstruct2, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));

  dds_typeinfo_t *type_info1, *type_info2;
  dds_return_t ret;
  ret = dds_dynamic_type_register (&dstruct2, &type_info2);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  ret = dds_dynamic_type_register (&dstruct1, &type_info1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  ddsi_typeid_t *type_id1, *type_id2;
  type_id1 = ddsi_typeid_dup (ddsi_typeinfo_complete_typeid (type_info1));
  type_id2 = ddsi_typeid_dup (ddsi_typeinfo_complete_typeid (type_info2));
  CU_ASSERT_EQ_FATAL (ddsi_typeid_compare (type_id1, type_id2), 0);

  ddsi_typeid_fini (type_id1);
  ddsrt_free (type_id1);
  ddsi_typeid_fini (type_id2);
  ddsrt_free (type_id2);

  dds_free_typeinfo (type_info1);
  dds_free_typeinfo (type_info2);
  dds_dynamic_type_unref (&dstruct1);
  dds_dynamic_type_unref (&dstruct2);
}

CU_Test (ddsc_dynamic_type, existing_nested_constructing, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dstruct_existing = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_nested_struct" });
  dds_dynamic_type_add_member (&dstruct_existing, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));

  dds_typeinfo_t *type_info_existing;
  dds_return_t ret = dds_dynamic_type_register (&dstruct_existing, &type_info_existing);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dstruct_nested = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_nested_struct" });
  dds_dynamic_type_add_member (&dstruct_nested, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_UINT32, "member_uint32"));

  dds_dynamic_type_t dstruct_parent = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dynamic_parent_struct" });
  dds_dynamic_type_add_member (&dstruct_parent, DDS_DYNAMIC_MEMBER (dds_dynamic_type_ref (&dstruct_nested), "member_struct"));

  dds_typeinfo_t *type_info_parent;
  ret = dds_dynamic_type_register (&dstruct_parent, &type_info_parent);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info_nested;
  ret = dds_dynamic_type_register (&dstruct_nested, &type_info_nested);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_typeid_compare (ddsi_typeinfo_complete_typeid (type_info_existing), ddsi_typeinfo_complete_typeid (type_info_nested)), 0);

  dds_free_typeinfo (type_info_existing);
  dds_free_typeinfo (type_info_parent);
  dds_free_typeinfo (type_info_nested);
  dds_dynamic_type_unref (&dstruct_existing);
  dds_dynamic_type_unref (&dstruct_parent);
  dds_dynamic_type_unref (&dstruct_nested);
}

CU_Test (ddsc_dynamic_type, nested_minimal_dependencies, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t leaf = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "MinimalDependencyLeaf" });
  CU_ASSERT_EQ_FATAL (leaf.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&leaf, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT32, "value")), DDS_RETCODE_OK);

  dds_dynamic_type_t middle = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "MinimalDependencyMiddle" });
  CU_ASSERT_EQ_FATAL (middle.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&middle, DDS_DYNAMIC_MEMBER (leaf, "leaf")), DDS_RETCODE_OK);

  dds_dynamic_type_t top = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "MinimalDependencyTop" });
  CU_ASSERT_EQ_FATAL (top.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&top, DDS_DYNAMIC_MEMBER (middle, "middle")), DDS_RETCODE_OK);

  /* Register only the root. The leaf's minimal TypeObject is generated before
     the middle type can acquire a reference to it. */
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (&top, &type_info), DDS_RETCODE_OK);
  struct ddsi_domaingv *gv = get_domaingv (participant);
  CU_ASSERT_FATAL (ddsi_type_resolved (gv, top.x[0], DDSI_TYPE_INCLUDE_DEPS));
  CU_ASSERT (ddsi_type_resolved (gv, top.x[1], DDSI_TYPE_INCLUDE_DEPS));
  CU_ASSERT_EQ_FATAL (type_info->x.minimal.dependent_typeids._length, 2);
  /* Inspect the local library directly: the public TypeObject lookup requires
     type discovery, which is optional for dynamic types. */
  for (uint32_t n = 0; n < type_info->x.minimal.dependent_typeids._length; n++)
  {
    const ddsi_typeid_t *type_id = (const ddsi_typeid_t *) &type_info->x.minimal.dependent_typeids._buffer[n].type_id;
    ddsrt_mutex_lock (&gv->typelib_lock);
    struct ddsi_type *type = ddsi_type_lookup_locked (gv, type_id);
    ddsi_typeobj_t *type_obj = type ? ddsi_type_get_typeobj (gv, type) : NULL;
    ddsrt_mutex_unlock (&gv->typelib_lock);
    CU_ASSERT_NEQ (type_obj, NULL);
    if (type_obj != NULL)
    {
      ddsi_typeobj_fini (type_obj);
      ddsrt_free (type_obj);
    }
  }

  dds_free_typeinfo (type_info);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_unref (&top), DDS_RETCODE_OK);
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_dynamic_type, abort_construction, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t empty = { 0 };
  CU_ASSERT_EQ (dds_dynamic_type_abort (NULL), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (dds_dynamic_type_abort (&empty), DDS_RETCODE_BAD_PARAMETER);

  dds_dynamic_type_t existing = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "AbortExisting" });
  CU_ASSERT_EQ_FATAL (existing.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&existing, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_UINT32, "value")), DDS_RETCODE_OK);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_register (&existing, &type_info), DDS_RETCODE_OK);

  dds_dynamic_type_t node = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "AbortNode" });
  CU_ASSERT_EQ_FATAL (node.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t sequence = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "AbortSequence",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&node))
  });
  CU_ASSERT_EQ_FATAL (sequence.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&node, DDS_DYNAMIC_MEMBER (sequence, "children")), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&node, DDS_DYNAMIC_MEMBER (dds_dynamic_type_ref (&existing), "existing")), DDS_RETCODE_OK);
  dds_dynamic_type_t other_handle = dds_dynamic_type_ref (&node);
  CU_ASSERT_EQ_FATAL (other_handle.ret, DDS_RETCODE_OK);

  /* A failed construction operation poisons ret, but must not prevent cleanup.
     The separately held handle remains valid for unref after abandoning it. */
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_add_member (&node, ((dds_dynamic_member_descriptor_t) {
    .name = "duplicate_id", .id = 0, .type = DDS_DYNAMIC_TYPE_SPEC_PRIM (DDS_DYNAMIC_UINT32), .index = DDS_DYNAMIC_MEMBER_INDEX_END
  })), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ_FATAL (dds_dynamic_type_abort (&node), DDS_RETCODE_OK);
  CU_ASSERT_EQ (node.ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (((struct ddsi_type *) other_handle.x[0])->state, DDSI_TYPE_INVALID);
  CU_ASSERT_EQ (((struct ddsi_type *) other_handle.x[0])->xt._d, DDS_XTypes_TK_NONE);
  CU_ASSERT_EQ (dds_dynamic_type_abort (&other_handle), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_dynamic_type_abort (&existing), DDS_RETCODE_PRECONDITION_NOT_MET);
  CU_ASSERT_EQ (existing.ret, DDS_RETCODE_OK);

  dds_topic_descriptor_t *desc;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, participant, type_info, 0, &desc), DDS_RETCODE_OK);
  dds_delete_topic_descriptor (desc);
  CU_ASSERT_EQ (dds_dynamic_type_unref (&other_handle), DDS_RETCODE_OK);
  CU_ASSERT_EQ (dds_dynamic_type_unref (&node), DDS_RETCODE_OK);
  dds_free_typeinfo (type_info);
  CU_ASSERT_EQ (dds_dynamic_type_unref (&existing), DDS_RETCODE_OK);
}

CU_Test (ddsc_dynamic_type, recursive_struct_disabled, .init = dynamic_type_no_recursive_init, .fini = dynamic_type_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  CU_ASSERT_EQ_FATAL (gv->config.allow_recursive_types, 0);

  dds_dynamic_type_t dnode = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "NodeDisabled" });
  CU_ASSERT_EQ_FATAL (dnode.ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dseq = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "NodeDisabledSeq",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&dnode))
  });
  CU_ASSERT_EQ_FATAL (dseq.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dnode, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_INT32, "value"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dnode, DDS_DYNAMIC_MEMBER (dseq, "children"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info = NULL;
  ret = dds_dynamic_type_register (&dnode, &type_info);
  CU_ASSERT_NEQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (type_info, NULL);

  dds_dynamic_type_unref (&dnode);
}

CU_Test (ddsc_dynamic_type, recursive_struct_disabled_nested_cycle, .init = dynamic_type_no_recursive_init, .fini = dynamic_type_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  CU_ASSERT_EQ_FATAL (gv->config.allow_recursive_types, 0);

  dds_dynamic_type_t droot = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "RootDisabled" });
  CU_ASSERT_EQ_FATAL (droot.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t da = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "ADisabled" });
  CU_ASSERT_EQ_FATAL (da.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t da_ref = dds_dynamic_type_ref (&da);
  CU_ASSERT_EQ_FATAL (da_ref.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t db = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "BDisabled" });
  CU_ASSERT_EQ_FATAL (db.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&db, DDS_DYNAMIC_MEMBER (dds_dynamic_type_ref (&da), "a"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dseqb = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "BDisabledSeq",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (db)
  });
  CU_ASSERT_EQ_FATAL (dseqb.ret, DDS_RETCODE_OK);

  ret = dds_dynamic_type_add_member (&da, DDS_DYNAMIC_MEMBER (dseqb, "bs"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&droot, DDS_DYNAMIC_MEMBER (da, "a"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info = NULL;
  ret = dds_dynamic_type_register (&droot, &type_info);
  CU_ASSERT_NEQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (droot.ret, ret);
  CU_ASSERT_EQ (type_info, NULL);

  ret = dds_dynamic_type_register (&da_ref, &type_info);
  CU_ASSERT_NEQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (da_ref.ret, ret);
  CU_ASSERT_EQ (type_info, NULL);

  dds_dynamic_type_unref (&droot);
  dds_dynamic_type_unref (&da_ref);
}

static void recursive_import_expect (const ddsi_typeinfo_t *type_info, const ddsi_typemap_t *type_map, dds_domainid_t domainid, dds_return_t expected)
{
  char *config = test_config_from_env (DDS_CONFIG, domainid);
  dds_entity_t import_domain = dds_create_domain (domainid, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (import_domain, 0);
  dds_entity_t import_participant = dds_create_participant (domainid, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (import_participant, 0);

  struct ddsi_domaingv *import_gv = get_domaingv (import_participant);
  struct ddsi_type *imported_minimal = NULL, *imported_complete = NULL;
  dds_return_t ret = ddsi_type_add (import_gv, &imported_minimal, &imported_complete, type_info, type_map);
  CU_ASSERT_EQ_FATAL (ret, expected);
  ddsrt_mutex_lock (&import_gv->typelib_lock);
  if (ret == DDS_RETCODE_OK)
  {
    if (imported_minimal)
      ddsi_type_unref_locked (import_gv, imported_minimal);
    if (imported_complete)
      ddsi_type_unref_locked (import_gv, imported_complete);
  }
  else
  {
    CU_ASSERT_EQ (imported_minimal, NULL);
    CU_ASSERT_EQ (imported_complete, NULL);
    CU_ASSERT_EQ (ddsi_type_lookup_locked (import_gv, ddsi_typeinfo_minimal_typeid (type_info)), NULL);
    CU_ASSERT_EQ (ddsi_type_lookup_locked (import_gv, ddsi_typeinfo_complete_typeid (type_info)), NULL);
  }
  ddsrt_mutex_unlock (&import_gv->typelib_lock);

  ret = dds_delete (import_participant);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_delete (import_domain);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
}

static void mutate_recursive_scc_typeobject (ddsi_typemap_t *type_map)
{
  DDS_XTypes_TypeIdentifierTypeObjectPair *min_pair = &type_map->x.identifier_object_pair_minimal._buffer[0];
  CU_ASSERT_EQ_FATAL (min_pair->type_identifier._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (min_pair->type_object._d, DDS_XTypes_EK_MINIMAL);
  CU_ASSERT_EQ_FATAL (min_pair->type_object._u.minimal._d, DDS_XTypes_TK_STRUCTURE);
  CU_ASSERT_FATAL (min_pair->type_object._u.minimal._u.struct_type.member_seq._length > 0);
  min_pair->type_object._u.minimal._u.struct_type.member_seq._buffer[0].detail.name_hash[0] ^= 1;

  DDS_XTypes_TypeIdentifierTypeObjectPair *complete_pair = &type_map->x.identifier_object_pair_complete._buffer[0];
  CU_ASSERT_EQ_FATAL (complete_pair->type_identifier._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_pair->type_object._d, DDS_XTypes_EK_COMPLETE);
  CU_ASSERT_EQ_FATAL (complete_pair->type_object._u.complete._d, DDS_XTypes_TK_STRUCTURE);
  complete_pair->type_object._u.complete._u.struct_type.header.detail.type_name[0] ^= 1;
}

static void mutate_recursive_complete_scc_typeobject (ddsi_typemap_t *type_map)
{
  DDS_XTypes_TypeIdentifierTypeObjectPair *complete_pair = &type_map->x.identifier_object_pair_complete._buffer[0];
  CU_ASSERT_EQ_FATAL (complete_pair->type_identifier._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_pair->type_object._d, DDS_XTypes_EK_COMPLETE);
  CU_ASSERT_EQ_FATAL (complete_pair->type_object._u.complete._d, DDS_XTypes_TK_STRUCTURE);
  complete_pair->type_object._u.complete._u.struct_type.header.detail.type_name[0] ^= 1;
}

static void mutate_recursive_scc_pair_index_out_of_bounds (ddsi_typemap_t *type_map)
{
  DDS_XTypes_TypeIdentifier *min_id = &type_map->x.identifier_object_pair_minimal._buffer[0].type_identifier;
  DDS_XTypes_TypeIdentifier *complete_id = &type_map->x.identifier_object_pair_complete._buffer[0].type_identifier;
  CU_ASSERT_EQ_FATAL (min_id->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_id->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  min_id->_u.sc_component_id.scc_index = min_id->_u.sc_component_id.scc_length + 1;
  complete_id->_u.sc_component_id.scc_index = complete_id->_u.sc_component_id.scc_length + 1;
}

static void mutate_recursive_scc_length (ddsi_typeinfo_t *type_info, ddsi_typemap_t *type_map, int32_t length)
{
  DDS_XTypes_TypeIdentifier *min_ti = &type_info->x.minimal.typeid_with_size.type_id;
  DDS_XTypes_TypeIdentifier *complete_ti = &type_info->x.complete.typeid_with_size.type_id;
  DDS_XTypes_TypeIdentifier *min_map = &type_map->x.identifier_object_pair_minimal._buffer[0].type_identifier;
  DDS_XTypes_TypeIdentifier *complete_map = &type_map->x.identifier_object_pair_complete._buffer[0].type_identifier;
  CU_ASSERT_EQ_FATAL (min_ti->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_ti->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (min_map->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_map->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  min_ti->_u.sc_component_id.scc_length = length;
  complete_ti->_u.sc_component_id.scc_length = length;
  min_map->_u.sc_component_id.scc_length = length;
  complete_map->_u.sc_component_id.scc_length = length;
}

static void duplicate_first_scc_pair (dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair *seq)
{
  CU_ASSERT_EQ_FATAL (seq->_length, 1);
  CU_ASSERT_EQ_FATAL (seq->_maximum, 1);
  CU_ASSERT_NEQ_FATAL (seq->_buffer, NULL);
  CU_ASSERT_EQ_FATAL (seq->_buffer[0].type_identifier._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);

  DDS_XTypes_TypeIdentifierTypeObjectPair *buf = ddsrt_calloc (2, sizeof (*buf));
  CU_ASSERT_NEQ_FATAL (buf, NULL);
  buf[0] = seq->_buffer[0];
  buf[1].type_identifier = buf[0].type_identifier;
  buf[1].type_object._d = buf[0].type_object._d;
  ddsrt_free (seq->_buffer);
  seq->_buffer = buf;
  seq->_length = 2;
  seq->_maximum = 2;
  seq->_release = true;
}

static void mutate_recursive_scc_pair_duplicate_index (ddsi_typeinfo_t *type_info, ddsi_typemap_t *type_map)
{
  mutate_recursive_scc_length (type_info, type_map, 2);
  duplicate_first_scc_pair (&type_map->x.identifier_object_pair_minimal);
  duplicate_first_scc_pair (&type_map->x.identifier_object_pair_complete);
}

static void mutate_recursive_scc_wrong_equivalence_kind (ddsi_typemap_t *type_map)
{
  DDS_XTypes_TypeIdentifier *min_id = &type_map->x.identifier_object_pair_minimal._buffer[0].type_identifier;
  DDS_XTypes_TypeIdentifier *complete_id = &type_map->x.identifier_object_pair_complete._buffer[0].type_identifier;
  CU_ASSERT_EQ_FATAL (min_id->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (complete_id->_d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_EQ_FATAL (min_id->_u.sc_component_id.sc_component_id._d, DDS_XTypes_EK_MINIMAL);
  CU_ASSERT_EQ_FATAL (complete_id->_u.sc_component_id.sc_component_id._d, DDS_XTypes_EK_COMPLETE);
  min_id->_u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_COMPLETE;
  complete_id->_u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_MINIMAL;
}

CU_Test (ddsc_dynamic_type, recursive_struct, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dnode = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "Node" });
  CU_ASSERT_EQ_FATAL (dnode.ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dseq = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "NodeSeq",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&dnode))
  });
  CU_ASSERT_EQ_FATAL (dseq.ret, DDS_RETCODE_OK);

  dds_return_t ret = dds_dynamic_type_add_member (&dnode, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_INT32, "value"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dnode, DDS_DYNAMIC_MEMBER (dseq, "children"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_typeinfo_t *type_info;
  ret = dds_dynamic_type_register (&dnode, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_typeinfo *dti = (struct ddsi_typeinfo *) type_info;
  const ddsi_typeid_t *type_id = ddsi_typeinfo_complete_typeid (dti);
  CU_ASSERT_EQ_FATAL (type_id->x._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  const ddsi_typeid_t *minimal_type_id = ddsi_typeinfo_minimal_typeid (dti);
  CU_ASSERT_EQ_FATAL (minimal_type_id->x._d, DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT);
  CU_ASSERT_NEQ_FATAL (dnode.x[1], NULL);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type = ddsi_type_lookup (gv, type_id);
  CU_ASSERT_NEQ_FATAL (type, NULL);
  CU_ASSERT_EQ_FATAL (type->state, DDSI_TYPE_RESOLVED);

  unsigned char *typemap_ser;
  uint32_t typemap_ser_sz;
  ret = ddsi_type_get_typemap_ser (gv, type, &typemap_ser, &typemap_ser_sz);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  unsigned char *typeinfo_ser;
  uint32_t typeinfo_ser_sz;
  ret = ddsi_type_get_typeinfo_ser (gv, type, &typeinfo_ser, &typeinfo_ser_sz);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  ddsi_typemap_t *type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (type_map, NULL);

  char *config = test_config_from_env (DDS_CONFIG, 1);
  dds_entity_t import_domain = dds_create_domain (1, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (import_domain, 0);
  dds_entity_t import_participant = dds_create_participant (1, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (import_participant, 0);

  struct ddsi_domaingv *import_gv = get_domaingv (import_participant);
  struct ddsi_type *unresolved_minimal = NULL;
  ddsrt_mutex_lock (&import_gv->typelib_lock);
  ret = ddsi_type_ref_id_locked (import_gv, &unresolved_minimal, minimal_type_id);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (unresolved_minimal->state, DDSI_TYPE_UNRESOLVED);
  ddsrt_mutex_unlock (&import_gv->typelib_lock);

  struct ddsi_type *imported_minimal = NULL, *imported_complete = NULL;
  ret = ddsi_type_add (import_gv, &imported_minimal, &imported_complete, dti, type_map);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_FATAL (ddsi_type_resolved (import_gv, imported_minimal, DDSI_TYPE_IGNORE_DEPS));
  CU_ASSERT_FATAL (ddsi_type_resolved (import_gv, imported_complete, DDSI_TYPE_IGNORE_DEPS));
  CU_ASSERT_NEQ_FATAL (imported_minimal->scc, NULL);
  CU_ASSERT_EQ_FATAL (imported_minimal->scc->n_wire_types, 1);
  CU_ASSERT_FATAL (imported_minimal->scc->types[0] == imported_minimal);
  CU_ASSERT_EQ_FATAL (imported_minimal->scc->n_types, 2);
  CU_ASSERT_EQ_FATAL (imported_minimal->xt._u.structure.members.seq[1].type->xt._d, DDS_XTypes_TK_SEQUENCE);
  CU_ASSERT_FATAL (imported_minimal->scc->types[1] == imported_minimal->xt._u.structure.members.seq[1].type);
  CU_ASSERT_NEQ_FATAL (imported_complete->scc, NULL);
  CU_ASSERT_EQ_FATAL (imported_complete->scc->n_wire_types, 1);
  CU_ASSERT_FATAL (imported_complete->scc->types[0] == imported_complete);
  CU_ASSERT_EQ_FATAL (imported_complete->scc->n_types, 2);
  CU_ASSERT_EQ_FATAL (imported_complete->xt._u.structure.members.seq[1].type->xt._d, DDS_XTypes_TK_SEQUENCE);
  CU_ASSERT_FATAL (imported_complete->scc->types[1] == imported_complete->xt._u.structure.members.seq[1].type);

  ddsrt_mutex_lock (&import_gv->typelib_lock);
  ddsi_type_unref_locked (import_gv, unresolved_minimal);
  ddsi_type_unref_locked (import_gv, imported_minimal);
  ddsi_type_unref_locked (import_gv, imported_complete);
  ddsrt_mutex_unlock (&import_gv->typelib_lock);

  ret = dds_delete (import_participant);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_delete (import_domain);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  ddsi_typeinfo_t *bad_type_info;
  ddsi_typemap_t *bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_scc_typeobject (bad_type_map);
  recursive_import_expect (dti, bad_type_map, 2, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_complete_scc_typeobject (bad_type_map);
  recursive_import_expect (dti, bad_type_map, 3, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_scc_pair_index_out_of_bounds (bad_type_map);
  recursive_import_expect (dti, bad_type_map, 4, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  bad_type_info = ddsi_typeinfo_deser (typeinfo_ser, typeinfo_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_info, NULL);
  bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_scc_pair_duplicate_index (bad_type_info, bad_type_map);
  recursive_import_expect (bad_type_info, bad_type_map, 5, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typeinfo_fini (bad_type_info);
  ddsrt_free (bad_type_info);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_scc_wrong_equivalence_kind (bad_type_map);
  recursive_import_expect (dti, bad_type_map, 6, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  bad_type_info = ddsi_typeinfo_deser (typeinfo_ser, typeinfo_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_info, NULL);
  bad_type_map = ddsi_typemap_deser (typemap_ser, typemap_ser_sz);
  CU_ASSERT_NEQ_FATAL (bad_type_map, NULL);
  mutate_recursive_scc_length (bad_type_info, bad_type_map, 2);
  recursive_import_expect (bad_type_info, bad_type_map, 7, DDS_RETCODE_BAD_PARAMETER);
  ddsi_typeinfo_fini (bad_type_info);
  ddsrt_free (bad_type_info);
  ddsi_typemap_fini (bad_type_map);
  ddsrt_free (bad_type_map);

  ddsi_typemap_fini (type_map);
  ddsrt_free (type_map);
  ddsrt_free (typeinfo_ser);
  ddsrt_free (typemap_ser);

  dds_free_typeinfo (type_info);
  dds_dynamic_type_unref (&dnode);
}

CU_Test (ddsc_dynamic_type, recursive_two_slot_duplicate_sequence_register_all_reverse, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t da = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "DupSeqAllRevA" });
  CU_ASSERT_EQ_FATAL (da.ret, DDS_RETCODE_OK);
  dds_return_t ret = dds_dynamic_type_set_extensibility (&da, DDS_DYNAMIC_TYPE_EXT_APPENDABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dseq_a1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "dds_sequence_nonBasic",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&da))
  });
  CU_ASSERT_EQ_FATAL (dseq_a1.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&da, DDS_DYNAMIC_MEMBER (dseq_a1, "as"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t db = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "DupSeqAllRevB" });
  CU_ASSERT_EQ_FATAL (db.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_set_extensibility (&db, DDS_DYNAMIC_TYPE_EXT_APPENDABLE);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_dynamic_type_t dseq_a2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "dds_sequence_nonBasic",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&da))
  });
  CU_ASSERT_EQ_FATAL (dseq_a2.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&db, DDS_DYNAMIC_MEMBER (dseq_a2, "as"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dseq_b = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "dds_sequence_nonBasic",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&db))
  });
  CU_ASSERT_EQ_FATAL (dseq_b.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&da, DDS_DYNAMIC_MEMBER (dseq_b, "bs"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  /* This registration order reproduces the xmltype/dyntypelib order that exposed the leak. */
  dds_typeinfo_t *type_info_b;
  ret = dds_dynamic_type_register (&db, &type_info_b);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  dds_typeinfo_t *type_info_a;
  ret = dds_dynamic_type_register (&da, &type_info_a);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_free_typeinfo (type_info_a);
  dds_free_typeinfo (type_info_b);
  dds_dynamic_type_unref (&da);
  dds_dynamic_type_unref (&db);
}

static uint32_t count_scc_typeobject_pairs (const dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair *pairs)
{
  uint32_t count = 0;
  for (uint32_t n = 0; n < pairs->_length; n++)
  {
    if (pairs->_buffer[n].type_identifier._d == DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT)
      count++;
  }
  return count;
}

static void assert_idlc_complete_scc_count (const dds_topic_descriptor_t *desc, uint32_t count)
{
  ddsi_typemap_t *typemap = ddsi_typemap_deser (desc->type_mapping.data, desc->type_mapping.sz);
  CU_ASSERT_NEQ_FATAL (typemap, NULL);
  CU_ASSERT_EQ (count_scc_typeobject_pairs (&typemap->x.identifier_object_pair_complete), count);
  ddsi_typemap_fini (typemap);
  ddsrt_free (typemap);
}

static void assert_dynamic_type_matches_idlc (dds_dynamic_type_t *dtype, const dds_topic_descriptor_t *desc)
{
  dds_typeinfo_t *type_info;
  dds_return_t ret = dds_dynamic_type_register (dtype, &type_info);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  struct ddsi_typeinfo *dti = (struct ddsi_typeinfo *) type_info;

  ddsi_typeinfo_t *ti = ddsi_typeinfo_deser (desc->type_information.data, desc->type_information.sz);
  CU_ASSERT_NEQ_FATAL (ti, NULL);
  CU_ASSERT_EQ_FATAL (ddsi_typeid_compare (ddsi_typeinfo_minimal_typeid (dti), ddsi_typeinfo_minimal_typeid (ti)), 0);
  CU_ASSERT_EQ_FATAL (ddsi_typeid_compare (ddsi_typeinfo_complete_typeid (dti), ddsi_typeinfo_complete_typeid (ti)), 0);
  if (!ddsi_typeinfo_equal (dti, ti, DDSI_TYPE_INCLUDE_DEPS))
    CU_FAIL ("typeinfo not equal");

  struct ddsi_domaingv *gv = get_domaingv (participant);
  const ddsi_typeid_t *tid = ddsi_typeinfo_complete_typeid (dti);
  struct ddsi_type *t = ddsi_type_lookup (gv, tid);
  CU_ASSERT_NEQ_FATAL (t, NULL);

  unsigned char *data;
  uint32_t sz;
  ret = ddsi_type_get_typemap_ser (gv, t, &data, &sz);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ddsi_typemap_t *dtypemap = ddsi_typemap_deser (data, sz);
  ddsi_typemap_t *typemap = ddsi_typemap_deser (desc->type_mapping.data, desc->type_mapping.sz);
  ddsrt_free (data);
  CU_ASSERT_NEQ_FATAL (dtypemap, NULL);
  CU_ASSERT_NEQ_FATAL (typemap, NULL);

  if (!ddsi_typemap_equal (dtypemap, typemap))
    CU_FAIL ("typemap not equal");
  ddsi_typemap_fini (dtypemap);
  ddsi_typemap_fini (typemap);
  ddsrt_free (dtypemap);
  ddsrt_free (typemap);

  ddsi_typeinfo_fini (ti);
  ddsrt_free (ti);
  dds_free_typeinfo (type_info);
}

CU_Test (ddsc_dynamic_type, type_info, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  dds_dynamic_type_t dsub1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dsub1" });
  dds_dynamic_type_add_member (&dsub1, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_INT32, "m_int32"));

  dds_dynamic_type_t dsubsub1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dsubsub1" });
  dds_dynamic_type_add_member (&dsubsub1, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_BOOLEAN, "m_bool"));

  dds_dynamic_type_t dsubsub2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dsubsub2" });
  dds_dynamic_type_add_member (&dsubsub2, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_BOOLEAN, "m_bool"));

  dds_dynamic_type_t dsub2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dsub2" });
  dds_dynamic_type_add_member (&dsub2, DDS_DYNAMIC_MEMBER(dds_dynamic_type_ref (&dsubsub1), "m_subsub1")); // increase ref because type is re-used below
  dds_dynamic_type_add_member (&dsub2, DDS_DYNAMIC_MEMBER(dds_dynamic_type_ref (&dsubsub2), "m_subsub2")); // increase ref because type is re-used below

  dds_dynamic_type_t dseq = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) {
        .kind = DDS_DYNAMIC_SEQUENCE,
        .name = "dseq",
        .element_type = DDS_DYNAMIC_TYPE_SPEC(dds_dynamic_type_ref (&dsub2)),
        .num_bounds = 0
      });

  static const uint32_t bounds[] = { 10 };
  dds_dynamic_type_t darr = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) {
        .kind = DDS_DYNAMIC_ARRAY,
        .name = "darr",
        .element_type = DDS_DYNAMIC_TYPE_SPEC(dds_dynamic_type_ref (&dsub2)),
        .num_bounds = 1,
        .bounds = bounds
      });

  dds_dynamic_type_t dalias = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
      .kind = DDS_DYNAMIC_ALIAS,
      .base_type = DDS_DYNAMIC_TYPE_SPEC(dsubsub1),
      .name = "dalias"
  });

  dds_dynamic_type_t dunion = dds_dynamic_type_create (participant,
      (dds_dynamic_type_descriptor_t) {
        .kind = DDS_DYNAMIC_UNION,
        .discriminator_type = DDS_DYNAMIC_TYPE_SPEC_PRIM(DDS_DYNAMIC_INT32),
        .name = "dunion"
      });
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER_ID_PRIM(DDS_DYNAMIC_FLOAT64, "um_f", 100 /* has specific member id */, 2, ((int32_t[]) { 9, 10 })));
  dds_dynamic_type_add_member (&dunion, DDS_DYNAMIC_UNION_MEMBER(dds_dynamic_type_ref (&dsub1) /* increase ref because type is re-used */, "um_sub1", 2, ((int32_t[]) { 15, 16 })));

  dds_dynamic_type_t denum = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_ENUMERATION, .name = "denum" });
  dds_dynamic_type_add_enum_literal (&denum, "DE1", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);
  dds_dynamic_type_add_enum_literal (&denum, "DE2", DDS_DYNAMIC_ENUM_LITERAL_VALUE_AUTO, false);

  dds_dynamic_type_t dstruct = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dstruct" });
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER_PRIM(DDS_DYNAMIC_BOOLEAN, "m_bool"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dseq, "m_seq"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(darr, "m_arr"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dsub1, "m_sub1"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dsub2, "m_sub2"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dsubsub2, "m_subsub2"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dalias, "m_alias"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(dunion, "m_union"));
  dds_dynamic_type_add_member (&dstruct, DDS_DYNAMIC_MEMBER(denum, "m_enum"));

  assert_dynamic_type_matches_idlc (&dstruct, &dstruct_desc);
  dds_dynamic_type_unref (&dstruct);
}

CU_Test (ddsc_dynamic_type, type_info_multi_scc, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  assert_idlc_complete_scc_count (&dmulti_scc_desc, 2);

  dds_dynamic_type_t dcycle1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dcycle1" });
  CU_ASSERT_EQ_FATAL (dcycle1.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t dseq1 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "dcycle1_seq",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&dcycle1))
  });
  CU_ASSERT_EQ_FATAL (dseq1.ret, DDS_RETCODE_OK);
  dds_return_t ret = dds_dynamic_type_add_member (&dcycle1, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_INT32, "value"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dcycle1, DDS_DYNAMIC_MEMBER (dseq1, "next"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dcycle2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dcycle2" });
  CU_ASSERT_EQ_FATAL (dcycle2.ret, DDS_RETCODE_OK);
  dds_dynamic_type_t dseq2 = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) {
    .kind = DDS_DYNAMIC_SEQUENCE,
    .name = "dcycle2_seq",
    .element_type = DDS_DYNAMIC_TYPE_SPEC (dds_dynamic_type_ref (&dcycle2))
  });
  CU_ASSERT_EQ_FATAL (dseq2.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dcycle2, DDS_DYNAMIC_MEMBER_PRIM (DDS_DYNAMIC_INT32, "value"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dcycle2, DDS_DYNAMIC_MEMBER (dseq2, "next"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  dds_dynamic_type_t dmulti_scc = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dmulti_scc" });
  CU_ASSERT_EQ_FATAL (dmulti_scc.ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dmulti_scc, DDS_DYNAMIC_MEMBER (dcycle1, "a"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_dynamic_type_add_member (&dmulti_scc, DDS_DYNAMIC_MEMBER (dcycle2, "b"));
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  assert_dynamic_type_matches_idlc (&dmulti_scc, &dmulti_scc_desc);
  dds_dynamic_type_unref (&dmulti_scc);
}

CU_Test (ddsc_dynamic_type, struct_member_key, .init = dynamic_type_init, .fini = dynamic_type_fini)
{
  static const struct {
    dds_dynamic_type_descriptor_t member_type;
    dds_return_t ret;
  } tests[] = {
    { { .kind = DDS_DYNAMIC_INT32, .name = "m" }, DDS_RETCODE_OK },
    { { .kind = DDS_DYNAMIC_SEQUENCE, .name = "m", .element_type = TYPE_SPEC_PRIM_NC(DDS_DYNAMIC_INT32), .num_bounds = 0 }, DDS_RETCODE_OK }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    dds_dynamic_type_t dtype = dds_dynamic_type_create (participant, (dds_dynamic_type_descriptor_t) { .kind = DDS_DYNAMIC_STRUCTURE, .name = "dstruct" });
    CU_ASSERT_EQ_FATAL (dtype.ret, DDS_RETCODE_OK);
    dds_dynamic_type_t dm = dds_dynamic_type_create (participant, tests[i].member_type);
    dds_dynamic_type_add_member (&dtype, DDS_DYNAMIC_MEMBER(dm, "m"));
    dds_return_t ret = dds_dynamic_member_set_key (&dtype, 0, true);
    CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

    dds_typeinfo_t *type_info;
    ret = dds_dynamic_type_register (&dtype, &type_info);
    CU_ASSERT_EQ_FATAL (ret, tests[i].ret);

    dds_topic_descriptor_t *descriptor;
    ret = dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, participant, type_info, 0, &descriptor);
    CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

    char topic_name[100];
    create_unique_topic_name ("ddsc_dynamic_type", topic_name, sizeof (topic_name));
    dds_entity_t topic = dds_create_topic (participant, descriptor, topic_name, NULL, NULL);
    CU_ASSERT_GEQ_FATAL (topic, 0);

    dds_delete_topic_descriptor (descriptor);
    dds_free_typeinfo (type_info);
    dds_dynamic_type_unref (&dtype);
  }
}
