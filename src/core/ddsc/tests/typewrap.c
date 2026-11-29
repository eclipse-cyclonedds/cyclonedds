// Copyright(c) 2026 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#include "CUnit/Theory.h"
#include "dds/dds.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/threads.h"
#include "dds/ddsi/ddsi_domaingv.h"
#include "ddsi__dynamic_type.h"
#include "ddsi__typelib.h"
#include "ddsi__typewrap.h"
#include "ddsi__xt_impl.h"
#include "test_util.h"
#include "TypeBuilderTypes.h"

/* Run in isolation so we can check the type library state in the test. */
#define DDS_CONFIG "<Discovery><Tag>ddsc_typewrap_${CYCLONEDDS_PID}</Tag></Discovery>"

static dds_entity_t domain = 0, participant = 0;
static bool fail_realloc_enabled = false;
static size_t fail_realloc_size = 0;

static void *test_malloc (size_t size)
{
  return malloc (size);
}

static void *test_calloc (size_t count, size_t size)
{
  return calloc (count, size);
}

static void *test_realloc (void *ptr, size_t size)
{
  if (fail_realloc_enabled && size == fail_realloc_size)
    return NULL;
  return realloc (ptr, size);
}

static void test_free (void *ptr)
{
  free (ptr);
}

static void install_realloc_failure (size_t size)
{
  fail_realloc_size = size;
  fail_realloc_enabled = true;
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) {
    .malloc = test_malloc,
    .calloc = test_calloc,
    .realloc = test_realloc,
    .free = test_free
  });
}

static void restore_allocator (void)
{
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) { 0 });
  fail_realloc_enabled = false;
  fail_realloc_size = 0;
}

static void typewrap_init (void)
{
  char *config = test_config_from_env (DDS_CONFIG, 0);
  domain = dds_create_domain (0, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (domain, 0);
  participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant, 0);
}

static void typewrap_no_recursive_init (void)
{
  char *config = test_config_from_env (DDS_CONFIG ",<Compatibility><AllowRecursiveTypes>false</AllowRecursiveTypes></Compatibility>", 0);
  domain = dds_create_domain (0, config);
  ddsrt_free (config);
  CU_ASSERT_GEQ_FATAL (domain, 0);
  participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GEQ_FATAL (participant, 0);
}

static void typewrap_fini (void)
{
  dds_return_t ret = dds_delete (participant);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = dds_delete (domain);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
}

struct enum_literal {
  const char *name;
  int32_t value;
};

struct bitflag {
  const char *name;
  uint16_t position;
};

struct struct_member {
  const char *name;
  uint32_t id;
};

struct union_member {
  const char *name;
  uint32_t id;
  int32_t label;
};

static void check_typeobject (
    const struct DDS_XTypes_TypeObject *typeobj,
    dds_return_t expected_ret)
{
  ddsi_typeid_t typeid;
  dds_return_t ret = ddsi_typeobj_get_hash_id (typeobj, &typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    ret = ddsi_type_add_typeobj (gv, type, typeobj);
    CU_ASSERT_EQ (ret, expected_ret);
    ddsi_type_unref_locked (gv, type);
  }
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

static void init_test_hash_id (ddsi_typeid_t *typeid, uint8_t discriminator)
{
  memset (typeid, 0, sizeof (*typeid));
  typeid->x._d = DDS_XTypes_EK_COMPLETE;
  typeid->x._u.equivalence_hash[0] = discriminator;
}

static void init_struct_dependency_typeobject (
    struct DDS_XTypes_TypeObject *typeobj,
    struct DDS_XTypes_CompleteStructMember *member,
    const char *type_name,
    const char *member_name,
    uint32_t member_id,
    const ddsi_typeid_t *member_typeid)
{
  memset (member, 0, sizeof (*member));
  member->common.member_id = member_id;
  member->common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
  member->common.member_type_id = member_typeid->x;
  ddsrt_strlcpy (member->detail.name, member_name, sizeof (member->detail.name));

  *typeobj = (struct DDS_XTypes_TypeObject) {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_STRUCTURE,
      ._u.struct_type = {
        .struct_flags = DDS_XTypes_IS_FINAL,
        .member_seq = {
          ._maximum = 1,
          ._length = 1,
          ._buffer = member,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj->_u.complete._u.struct_type.header.detail.type_name, type_name,
      sizeof (typeobj->_u.complete._u.struct_type.header.detail.type_name));
}

CU_Test (ddsc_typewrap, recursive_type_validation, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);

  struct ddsi_type self_alias = {0};
  init_test_hash_id (&self_alias.xt.id, 1);
  self_alias.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  self_alias.xt._d = DDS_XTypes_TK_ALIAS;
  self_alias.xt._u.alias.related_type = &self_alias;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &self_alias), DDS_RETCODE_BAD_PARAMETER);

  struct ddsi_type direct_recursive_struct = {0};
  struct xt_struct_member direct_recursive_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &direct_recursive_struct
  };
  init_test_hash_id (&direct_recursive_struct.xt.id, 2);
  direct_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  direct_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  direct_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  direct_recursive_struct.xt._u.structure.members.length = 1;
  direct_recursive_struct.xt._u.structure.members.seq = &direct_recursive_member;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &direct_recursive_struct), DDS_RETCODE_BAD_PARAMETER);

  struct ddsi_type sequence_recursive_struct = {0}, sequence = {0};
  struct xt_struct_member sequence_recursive_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &sequence
  };
  init_test_hash_id (&sequence_recursive_struct.xt.id, 3);
  sequence_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  sequence_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  sequence_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  sequence_recursive_struct.xt._u.structure.members.length = 1;
  sequence_recursive_struct.xt._u.structure.members.seq = &sequence_recursive_member;
  init_test_hash_id (&sequence.xt.id, 4);
  sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  sequence.xt._u.seq.c.element_type = &sequence_recursive_struct;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &sequence_recursive_struct), DDS_RETCODE_OK);

  struct ddsi_type alias_element_recursive_struct = {0}, alias_element_sequence = {0}, alias_element = {0};
  struct xt_struct_member alias_element_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &alias_element_sequence
  };
  init_test_hash_id (&alias_element_recursive_struct.xt.id, 5);
  alias_element_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  alias_element_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  alias_element_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  alias_element_recursive_struct.xt._u.structure.members.length = 1;
  alias_element_recursive_struct.xt._u.structure.members.seq = &alias_element_member;
  init_test_hash_id (&alias_element_sequence.xt.id, 6);
  alias_element_sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  alias_element_sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  alias_element_sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  alias_element_sequence.xt._u.seq.c.element_type = &alias_element;
  init_test_hash_id (&alias_element.xt.id, 7);
  alias_element.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  alias_element.xt._d = DDS_XTypes_TK_ALIAS;
  alias_element.xt._u.alias.related_type = &alias_element_recursive_struct;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &alias_element_recursive_struct), DDS_RETCODE_OK);

  struct ddsi_type top_alias = {0}, top_alias_recursive_struct = {0}, top_alias_sequence = {0};
  struct xt_struct_member top_alias_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &top_alias_sequence
  };
  init_test_hash_id (&top_alias.xt.id, 8);
  top_alias.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  top_alias.xt._d = DDS_XTypes_TK_ALIAS;
  top_alias.xt._u.alias.related_type = &top_alias_recursive_struct;
  init_test_hash_id (&top_alias_recursive_struct.xt.id, 9);
  top_alias_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  top_alias_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  top_alias_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  top_alias_recursive_struct.xt._u.structure.members.length = 1;
  top_alias_recursive_struct.xt._u.structure.members.seq = &top_alias_member;
  init_test_hash_id (&top_alias_sequence.xt.id, 10);
  top_alias_sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  top_alias_sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  top_alias_sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  top_alias_sequence.xt._u.seq.c.element_type = &top_alias;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &top_alias), DDS_RETCODE_OK);

  /* Start at the typedef-like alias to verify cycle validity is independent of
     the root and of which edge closes the cycle. */
  struct ddsi_type sequence_alias = {0}, alias_sequence = {0}, alias_sequence_recursive_struct = {0};
  struct xt_struct_member sequence_alias_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &sequence_alias
  };
  init_test_hash_id (&sequence_alias.xt.id, 11);
  sequence_alias.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  sequence_alias.xt._d = DDS_XTypes_TK_ALIAS;
  sequence_alias.xt._u.alias.related_type = &alias_sequence;
  init_test_hash_id (&alias_sequence.xt.id, 12);
  alias_sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  alias_sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  alias_sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  alias_sequence.xt._u.seq.c.element_type = &alias_sequence_recursive_struct;
  init_test_hash_id (&alias_sequence_recursive_struct.xt.id, 13);
  alias_sequence_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  alias_sequence_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  alias_sequence_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  alias_sequence_recursive_struct.xt._u.structure.members.length = 1;
  alias_sequence_recursive_struct.xt._u.structure.members.seq = &sequence_alias_member;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &sequence_alias), DDS_RETCODE_OK);

  struct ddsi_type int32_type = { .xt = { ._d = DDS_XTypes_TK_INT32 } };
  struct ddsi_type optional_child = {0}, key_context_parent = {0};
  struct xt_struct_member optional_child_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_OPTIONAL,
    .type = &int32_type
  };
  struct xt_struct_member key_context_members[] = {
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &optional_child },
    { .id = 2, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &optional_child }
  };
  init_test_hash_id (&optional_child.xt.id, 14);
  optional_child.state = DDSI_TYPE_RESOLVED;
  optional_child.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  optional_child.xt._d = DDS_XTypes_TK_STRUCTURE;
  optional_child.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  optional_child.xt._u.structure.members.length = 1;
  optional_child.xt._u.structure.members.seq = &optional_child_member;
  init_test_hash_id (&key_context_parent.xt.id, 15);
  key_context_parent.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  key_context_parent.xt._d = DDS_XTypes_TK_STRUCTURE;
  key_context_parent.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  key_context_parent.xt._u.structure.members.length = sizeof (key_context_members) / sizeof (key_context_members[0]);
  key_context_parent.xt._u.structure.members.seq = key_context_members;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &key_context_parent), DDS_RETCODE_BAD_PARAMETER);
}

CU_Test (ddsc_typewrap, recursive_type_validation_disabled, .init = typewrap_no_recursive_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  CU_ASSERT_EQ_FATAL (gv->config.allow_recursive_types, 0);

  struct ddsi_type recursive_struct = {0}, sequence = {0};
  struct xt_struct_member recursive_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &sequence
  };
  init_test_hash_id (&recursive_struct.xt.id, 1);
  recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  recursive_struct.xt._u.structure.members.length = 1;
  recursive_struct.xt._u.structure.members.seq = &recursive_member;
  init_test_hash_id (&sequence.xt.id, 2);
  sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  sequence.xt._u.seq.c.element_type = &recursive_struct;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &recursive_struct), DDS_RETCODE_BAD_PARAMETER);

  struct ddsi_type int32_type = { .xt = { ._d = DDS_XTypes_TK_INT32 } };
  struct ddsi_type non_recursive_struct = {0};
  struct xt_struct_member non_recursive_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &int32_type
  };
  init_test_hash_id (&non_recursive_struct.xt.id, 3);
  non_recursive_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  non_recursive_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  non_recursive_struct.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  non_recursive_struct.xt._u.structure.members.length = 1;
  non_recursive_struct.xt._u.structure.members.seq = &non_recursive_member;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &non_recursive_struct), DDS_RETCODE_OK);
}

CU_Test (ddsc_typewrap, recursive_type_assignability, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type rd_struct = { .refc = 1 }, rd_sequence = { .refc = 1 },
    wr_struct = { .refc = 1 }, wr_sequence = { .refc = 1 };
  struct xt_struct_member rd_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &rd_sequence
  };
  struct xt_struct_member wr_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &wr_sequence
  };
  init_test_hash_id (&rd_struct.xt.id, 10);
  rd_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  rd_struct.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  rd_struct.xt._u.structure.members.length = 1;
  rd_struct.xt._u.structure.members.seq = &rd_member;
  init_test_hash_id (&rd_sequence.xt.id, 11);
  rd_sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  rd_sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  rd_sequence.xt._u.seq.c.element_type = &rd_struct;

  init_test_hash_id (&wr_struct.xt.id, 12);
  wr_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  wr_struct.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  wr_struct.xt._u.structure.members.length = 1;
  wr_struct.xt._u.structure.members.seq = &wr_member;
  init_test_hash_id (&wr_sequence.xt.id, 13);
  wr_sequence.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_sequence.xt._d = DDS_XTypes_TK_SEQUENCE;
  wr_sequence.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  wr_sequence.xt._u.seq.c.element_type = &wr_struct;
  /* The reader accepts this bound. The different minimal definitions still
     require structural comparison around the recursion. */
  wr_sequence.xt._u.seq.bound = 1;

  dds_type_consistency_enforcement_qospolicy_t tce = {
    .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION,
    .ignore_sequence_bounds = true,
    .ignore_string_bounds = true
  };
  struct ddsi_non_assignability_reason reason;
  CU_ASSERT_EQ_FATAL (ddsi_xt_validate (gv, &rd_struct), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_xt_validate (gv, &wr_struct), DDS_RETCODE_OK);
  CU_ASSERT (ddsi_xt_is_assignable_from (gv, &rd_struct.xt, &wr_struct.xt, &tce, &reason, 0));

  struct ddsi_type rd_sequence_a = {0}, rd_sequence_b = {0}, wr_sequence_a = {0}, wr_sequence_b = {0};
  init_test_hash_id (&rd_sequence_a.xt.id, 14);
  rd_sequence_a.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_sequence_a.xt._d = DDS_XTypes_TK_SEQUENCE;
  rd_sequence_a.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  rd_sequence_a.xt._u.seq.c.element_type = &rd_sequence_b;
  init_test_hash_id (&rd_sequence_b.xt.id, 15);
  rd_sequence_b.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_sequence_b.xt._d = DDS_XTypes_TK_SEQUENCE;
  rd_sequence_b.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  rd_sequence_b.xt._u.seq.c.element_type = &rd_sequence_a;

  init_test_hash_id (&wr_sequence_a.xt.id, 16);
  wr_sequence_a.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_sequence_a.xt._d = DDS_XTypes_TK_SEQUENCE;
  wr_sequence_a.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  wr_sequence_a.xt._u.seq.c.element_type = &wr_sequence_b;
  init_test_hash_id (&wr_sequence_b.xt.id, 17);
  wr_sequence_b.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_sequence_b.xt._d = DDS_XTypes_TK_SEQUENCE;
  wr_sequence_b.xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT1;
  wr_sequence_b.xt._u.seq.c.element_type = &wr_sequence_a;

  CU_ASSERT_EQ (ddsi_xt_validate (gv, &rd_sequence_a), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &wr_sequence_a), DDS_RETCODE_BAD_PARAMETER);
}

CU_Test (ddsc_typewrap, keyholder_releases_removed_member_annotations, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type int32_type = { .refc = 1 };
  int32_type.xt._d = DDS_XTypes_TK_INT32;

  struct DDS_XTypes_AnnotationParameterValue rd_min = {0}, rd_max = {0}, wr_min = {0}, wr_max = {0};
  struct DDS_XTypes_AppliedBuiltinMemberAnnotations rd_nonkey_annotations = {
    .unit = "rd",
    .min = &rd_min,
    .max = &rd_max,
    .hash_id = "rd_hash"
  };
  struct DDS_XTypes_AppliedBuiltinMemberAnnotations wr_nonkey_annotations = {
    .unit = "wr",
    .min = &wr_min,
    .max = &wr_max,
    .hash_id = "wr_hash"
  };

  struct xt_struct_member rd_nested_members[] = {
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &int32_type },
    { .id = 2, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &int32_type,
      .detail = { .annotations = { .ann_builtin = &rd_nonkey_annotations } } }
  };
  struct xt_struct_member wr_nested_members[] = {
    /* A distinct try-construct setting on the retained key keeps the
       nested definitions distinct through both key projections. */
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT2 | DDS_XTypes_IS_KEY, .type = &int32_type },
    { .id = 2, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &int32_type,
      .detail = { .annotations = { .ann_builtin = &wr_nonkey_annotations } } }
  };
  struct ddsi_type rd_nested = { .refc = 1 }, wr_nested = { .refc = 1 };
  init_test_hash_id (&rd_nested.xt.id, 20);
  rd_nested.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_nested.xt._d = DDS_XTypes_TK_STRUCTURE;
  rd_nested.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  rd_nested.xt._u.structure.members.length = 2;
  rd_nested.xt._u.structure.members.seq = rd_nested_members;
  init_test_hash_id (&wr_nested.xt.id, 21);
  wr_nested.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_nested.xt._d = DDS_XTypes_TK_STRUCTURE;
  wr_nested.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  wr_nested.xt._u.structure.members.length = 2;
  wr_nested.xt._u.structure.members.seq = wr_nested_members;

  struct xt_struct_member rd_top_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY,
    .type = &rd_nested
  };
  struct xt_struct_member wr_top_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY,
    .type = &wr_nested
  };
  struct ddsi_type rd_top = { .refc = 1 }, wr_top = { .refc = 1 };
  init_test_hash_id (&rd_top.xt.id, 22);
  rd_top.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_top.xt._d = DDS_XTypes_TK_STRUCTURE;
  rd_top.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  rd_top.xt._u.structure.members.length = 1;
  rd_top.xt._u.structure.members.seq = &rd_top_member;
  init_test_hash_id (&wr_top.xt.id, 23);
  wr_top.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_top.xt._d = DDS_XTypes_TK_STRUCTURE;
  wr_top.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  wr_top.xt._u.structure.members.length = 1;
  wr_top.xt._u.structure.members.seq = &wr_top_member;

  dds_type_consistency_enforcement_qospolicy_t tce = {
    .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION,
    .ignore_member_names = true
  };
  struct ddsi_non_assignability_reason reason;
  CU_ASSERT (ddsi_xt_is_assignable_from (gv, &rd_top.xt, &wr_top.xt, &tce, &reason, 0));
}

static void init_assignability_struct (struct ddsi_type *type, uint8_t id, DDS_XTypes_StructTypeFlag flags,
    uint32_t n_members, struct xt_struct_member *members)
{
  *type = (struct ddsi_type) {
    .refc = 1,
    .xt = { .kind = DDSI_TYPEID_KIND_COMPLETE, ._d = DDS_XTypes_TK_STRUCTURE,
      ._u.structure = { .flags = flags, .members = { .length = n_members, .seq = members } } }
  };
  init_test_hash_id (&type->xt.id, id);
}

static void init_assignability_sequence (struct ddsi_type *seq, struct ddsi_type *element, uint8_t bound, bool minimal)
{
  const DDS_XTypes_EquivalenceKind ek = minimal ? DDS_XTypes_EK_MINIMAL : DDS_XTypes_EK_COMPLETE;
  *seq = (struct ddsi_type) {
    .refc = 1,
    .xt = { .kind = minimal ? DDSI_TYPEID_KIND_PLAIN_COLLECTION_MINIMAL : DDSI_TYPEID_KIND_PLAIN_COLLECTION_COMPLETE,
      ._d = DDS_XTypes_TK_SEQUENCE, ._u.seq = { .bound = bound,
        .c = { .ek = ek, .element_flags = DDS_XTypes_TRY_CONSTRUCT1, .element_type = element } },
      .id.x = { ._d = DDS_XTypes_TI_PLAIN_SEQUENCE_SMALL, ._u.seq_sdefn = { .bound = bound,
        .header = { .equiv_kind = ek, .element_flags = DDS_XTypes_TRY_CONSTRUCT1 }, .element_identifier = &element->xt.id.x } } }
  };
}

CU_TheoryDataPoints (ddsc_typewrap, strong_assignability_minimal_equivalence) = {
  CU_DataPoints (bool, false, true), /* recursive */
  CU_DataPoints (bool, false, true), /* equal minimal definitions */
  CU_DataPoints (bool, false, true), /* minimal reader */
  CU_DataPoints (bool, false, true)  /* minimal writer */
};

CU_Theory ((bool recursive, bool equivalent, bool minimal_reader, bool minimal_writer), ddsc_typewrap,
    strong_assignability_minimal_equivalence, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type integer = { .refc = 1, .xt = { .kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE,
    ._d = DDS_XTypes_TK_INT32, .id.x._d = DDS_XTypes_TK_INT32 } };
  struct ddsi_type payload[2], strings[2], children[2], outer[2];
  struct xt_union_member cases[2][2];
  struct DDS_XTypes_TypeIdentifier minimal_id[2] = {0}, complete_id[2] = {0};
  int32_t labels[] = { 0, 1 };
  const bool minimal[] = { minimal_reader, minimal_writer };

  for (uint8_t i = 0; i < 2; i++)
  {
    /* Reader bound 8 accepts both writer bounds. The qualified type names
       differ in every case and appear only in the complete definition. */
    const uint8_t bound = equivalent || i == 0 ? 8 : 4;
    strings[i] = (struct ddsi_type) { .refc = 1, .xt = { .kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE,
      ._d = DDS_XTypes_TK_STRING8, ._u.str8.bound = bound,
      .id.x = { ._d = DDS_XTypes_TI_STRING8_SMALL, ._u.string_sdefn.bound = bound } } };
    init_assignability_sequence (&children[i], &payload[i], 0, false);
    for (uint8_t j = 0; j < 2; j++)
    {
      cases[i][j] = (struct xt_union_member) { .id = j, .flags = DDS_XTypes_TRY_CONSTRUCT1,
        .label_seq = { ._length = 1, ._maximum = 1, ._buffer = &labels[j] }, .type = j == 0 ? &strings[i] : &children[i] };
      ddsrt_strlcpy (cases[i][j].detail.name, j == 0 ? "value" : "next", sizeof (cases[i][j].detail.name));
      ddsi_xt_get_namehash (cases[i][j].detail.name_hash, cases[i][j].detail.name);
    }
    payload[i] = (struct ddsi_type) { .refc = 1, .xt = { .kind = DDSI_TYPEID_KIND_COMPLETE,
      ._d = DDS_XTypes_TK_UNION, ._u.union_type = { .flags = DDS_XTypes_IS_FINAL,
        .disc_type = &integer, .disc_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY,
        .members = { .length = recursive ? 2u : 1u, .seq = cases[i] } } } };
    struct xt_type_detail *detail = &payload[i].xt._u.union_type.detail;
    ddsrt_strlcpy (detail->type_name, i == 0 ? "ReaderPayload" : "WriterPayload", sizeof (detail->type_name));
    ddsi_xt_get_typeid_impl (&payload[i].xt, &complete_id[i], DDSI_TYPEID_KIND_COMPLETE);
    ddsi_xt_get_typeid_impl (&payload[i].xt, &minimal_id[i], DDSI_TYPEID_KIND_MINIMAL);
    CU_ASSERT_EQ (minimal_id[i]._d, recursive ? DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT : DDS_XTypes_EK_MINIMAL);

    if (minimal[i])
    {
      payload[i].xt.kind = DDSI_TYPEID_KIND_MINIMAL;
      detail->type_name[0] = 0;
      cases[i][0].detail.name[0] = cases[i][1].detail.name[0] = 0;
      init_assignability_sequence (&children[i], &payload[i], 0, true);
    }
    payload[i].xt.id.x = minimal[i] ? minimal_id[i] : complete_id[i];
    /* Different outer bounds require the sequence to check its element types. */
    init_assignability_sequence (&outer[i], &payload[i], i == 0 ? 8 : 4, minimal[i]);
  }
  CU_ASSERT_NEQ (ddsi_typeid_compare_impl (&complete_id[0], &complete_id[1]), 0);
  CU_ASSERT_EQ (ddsi_typeid_compare_impl (&minimal_id[0], &minimal_id[1]) == 0, equivalent);

  const dds_type_consistency_enforcement_qospolicy_t tce = { .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION };
  struct ddsi_non_assignability_reason reason;
  /* Direct ordinary comparison reaches the same strong check through the
     'next' case of a recursive union. Being active cannot grant equivalence. */
  CU_ASSERT_EQ (ddsi_xt_is_assignable_from (gv, &payload[0].xt, &payload[1].xt, &tce, &reason,
      DDSI_NONASSIGN_REASON_DETAIL_PATH), !recursive || equivalent);
  if (recursive && !equivalent)
  {
    CU_ASSERT_EQ (reason.code, DDSI_NONASSIGN_WR_TYPE_NOT_DELIMITED);
    CU_ASSERT (strstr (reason.path, "[] <= writer ") != NULL);
  }

  CU_ASSERT_EQ (ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason,
      DDSI_NONASSIGN_REASON_DETAIL_PATH), equivalent);
  CU_ASSERT_EQ (reason.code, equivalent ? DDSI_NONASSIGN_ASSIGNABLE : DDSI_NONASSIGN_WR_TYPE_NOT_DELIMITED);
  if (!equivalent)
  {
    CU_ASSERT_EQ (reason.t1_typekind, DDS_XTypes_TK_UNION);
    CU_ASSERT_EQ (reason.t2_typekind, DDS_XTypes_TK_UNION);
    CU_ASSERT_EQ (strcmp (reason.path, "reader [] <= writer []"), 0);
  }

  if (!recursive && !equivalent)
  {
    /* With a key discriminator, KeyHolder drops every union case. The
       resulting unions are minimally equivalent even though the originals
       have distinct string bounds. */
    struct ddsi_type keyed[2];
    struct xt_struct_member field[2];
    for (uint8_t i = 0; i < 2; i++)
    {
      field[i] = (struct xt_struct_member) { .id = 1,
        .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &payload[i] };
      init_assignability_struct (&keyed[i], (uint8_t) (1 + i), DDS_XTypes_IS_MUTABLE, 1, &field[i]);
      keyed[i].xt.kind = minimal[i] ? DDSI_TYPEID_KIND_MINIMAL : DDSI_TYPEID_KIND_COMPLETE;
      ddsi_xt_get_typeid_impl (&keyed[i].xt, &keyed[i].xt.id.x, keyed[i].xt.kind);
    }
    CU_ASSERT (ddsi_xt_is_assignable_from (gv, &keyed[0].xt, &keyed[1].xt, &tce, &reason, 0));
  }
}

static ddsrt_thread_local size_t assignability_callocs;

static void *count_assignability_calloc (size_t count, size_t size)
{
  assignability_callocs++;
  return calloc (count, size);
}

static void counting_typewrap_init (void)
{
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) { .calloc = count_assignability_calloc });
  typewrap_init ();
}

static void typewrap_allocator_fini (void)
{
  typewrap_fini ();
  restore_allocator ();
}

static void refresh_minimal_struct_id (struct ddsi_type *type)
{
  struct DDS_XTypes_TypeIdentifier id = {0};
  ddsi_xt_get_typeid_impl (&type->xt, &id, DDSI_TYPEID_KIND_MINIMAL);
  CU_ASSERT_EQ_FATAL (id._d, DDS_XTypes_EK_MINIMAL);
  type->xt.kind = DDSI_TYPEID_KIND_MINIMAL;
  type->xt.id.x = id;
}

CU_Test (ddsc_typewrap, shared_key_member_assignability, .init = counting_typewrap_init, .fini = typewrap_allocator_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type strings[2], nested[2], second[2], outer[2];
  struct xt_struct_member key[2], fields[2][2];
  for (uint8_t i = 0; i < 2; i++)
  {
    /* Compatible, distinct bounds keep both aggregates from taking the
       minimal-equivalence shortcut before their members are compared. */
    const uint8_t bound = i == 0 ? 8 : 4;
    strings[i] = (struct ddsi_type) { .refc = 1, .xt = { .kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE,
      ._d = DDS_XTypes_TK_STRING8, .id.x = { ._d = DDS_XTypes_TI_STRING8_SMALL, ._u.string_sdefn.bound = bound },
      ._u.str8.bound = bound } };
    key[i] = (struct xt_struct_member) { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &strings[i] };
    init_assignability_struct (&nested[i], (uint8_t) (1 + i), DDS_XTypes_IS_MUTABLE, 1, &key[i]);
    refresh_minimal_struct_id (&nested[i]);
    second[i] = nested[i];
    for (uint8_t j = 0; j < 2; j++)
      fields[i][j] = (struct xt_struct_member) { .id = j, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &nested[i] };
    init_assignability_struct (&outer[i], (uint8_t) (5 + i), DDS_XTypes_IS_MUTABLE, 2, fields[i]);
    refresh_minimal_struct_id (&outer[i]);
  }
  const dds_type_consistency_enforcement_qospolicy_t tce = {
    .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION, .ignore_string_bounds = true, .ignore_member_names = true
  };
  struct ddsi_non_assignability_reason reason;
  /* All minimal IDs are stored. Replacing the second field's type with an
     identical copy changes only whether its type pair was visited before. */
  assignability_callocs = 0;
  const bool shared = ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason, 0);
  const size_t n_shared = assignability_callocs;
  fields[0][1].type = &second[0];
  fields[1][1].type = &second[1];
  assignability_callocs = 0;
  const bool separate = ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason, 0);
  const size_t n_separate = assignability_callocs;
  CU_ASSERT (shared && separate);
  CU_ASSERT_LT (n_shared, n_separate);

  /* The same nested pair passes KeyErased with bounds ignored. KeyHolder
     must still enforce the bound on its string key. */
  strings[1].xt.id.x._u.string_sdefn.bound = 16;
  strings[1].xt._u.str8.bound = 16;
  refresh_minimal_struct_id (&nested[1]);
  second[1] = nested[1];
  for (uint8_t i = 0; i < 2; i++)
  {
    outer[i].xt._u.structure.members.length = 1;
    fields[i][0].flags = DDS_XTypes_TRY_CONSTRUCT1;
    refresh_minimal_struct_id (&outer[i]);
  }
  CU_ASSERT (ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason, 0));
  for (uint8_t i = 0; i < 2; i++)
  {
    fields[i][0].flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY;
    refresh_minimal_struct_id (&outer[i]);
  }
  CU_ASSERT (!ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason, 0));
  CU_ASSERT_EQ (reason.code, DDSI_NONASSIGN_KEY_INCOMPATIBLE);
}

CU_Test (ddsc_typewrap, typeobject_fini_walks_mutated_owned_sequences)
{
  struct DDS_XTypes_AnnotationParameterValue ann_min = { ._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_AnnotationParameterValue ann_max = { ._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_AppliedBuiltinMemberAnnotations ann_builtin = {
    .unit = "octets",
    .min = &ann_min,
    .max = &ann_max,
    .hash_id = "owned-seq"
  };
  struct DDS_XTypes_AppliedAnnotationParameter ann_param = {
    .value = { ._d = DDS_XTypes_TK_INT32 }
  };
  struct DDS_XTypes_AppliedAnnotationParameterSeq ann_params = {
    ._maximum = 1,
    ._length = 1,
    ._buffer = &ann_param,
    ._release = false
  };
  struct DDS_XTypes_AppliedAnnotation ann_custom = {
    .annotation_typeid = { ._d = DDS_XTypes_TK_INT32 },
    .param_seq = &ann_params
  };
  struct DDS_XTypes_AppliedAnnotationSeq ann_custom_seq = {
    ._maximum = 1,
    ._length = 1,
    ._buffer = &ann_custom,
    ._release = false
  };

  struct xt_enum_literal enum_literal = {
    .value = 0,
    .detail = { .annotations = { .ann_builtin = &ann_builtin, .ann_custom = &ann_custom_seq } }
  };
  ddsrt_strlcpy (enum_literal.detail.name, "literal", sizeof (enum_literal.detail.name));
  struct ddsi_type enum_type = { .refc = 1 };
  enum_type.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  enum_type.xt._d = DDS_XTypes_TK_ENUM;
  enum_type.xt._u.enum_type.bit_bound = 32;
  enum_type.xt._u.enum_type.literals.length = 1;
  enum_type.xt._u.enum_type.literals.seq = &enum_literal;
  ddsrt_strlcpy (enum_type.xt._u.enum_type.detail.type_name, "AnnotatedEnum", sizeof (enum_type.xt._u.enum_type.detail.type_name));

  struct DDS_XTypes_TypeObject enum_object;
  ddsi_xt_get_typeobject_kind_impl (&enum_type.xt, &enum_object, DDSI_TYPEID_KIND_COMPLETE);
  DDS_XTypes_CompleteEnumeratedLiteralSeq *literal_seq = &enum_object._u.complete._u.enumerated_type.literal_seq;
  CU_ASSERT_EQ_FATAL (literal_seq->_length, 1);
  CU_ASSERT_EQ_FATAL (literal_seq->_maximum, literal_seq->_length);
  CU_ASSERT_NEQ_FATAL (literal_seq->_buffer, NULL);
  CU_ASSERT_NEQ_FATAL (literal_seq->_buffer[0].detail.ann_builtin, NULL);
  CU_ASSERT_NEQ_FATAL (literal_seq->_buffer[0].detail.ann_custom, NULL);
  literal_seq->_length = 0;
  ddsi_typeobj_fini_impl (&enum_object);

  struct xt_bitflag bitflag = {
    .position = 0,
    .detail = { .annotations = { .ann_builtin = &ann_builtin, .ann_custom = &ann_custom_seq } }
  };
  ddsrt_strlcpy (bitflag.detail.name, "flag", sizeof (bitflag.detail.name));
  struct ddsi_type bitmask_type = { .refc = 1 };
  bitmask_type.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  bitmask_type.xt._d = DDS_XTypes_TK_BITMASK;
  bitmask_type.xt._u.bitmask.bit_bound = 32;
  bitmask_type.xt._u.bitmask.bitflags.length = 1;
  bitmask_type.xt._u.bitmask.bitflags.seq = &bitflag;
  ddsrt_strlcpy (bitmask_type.xt._u.bitmask.detail.type_name, "AnnotatedBitmask", sizeof (bitmask_type.xt._u.bitmask.detail.type_name));

  struct DDS_XTypes_TypeObject bitmask_object;
  ddsi_xt_get_typeobject_kind_impl (&bitmask_type.xt, &bitmask_object, DDSI_TYPEID_KIND_COMPLETE);
  DDS_XTypes_CompleteBitflagSeq *flag_seq = &bitmask_object._u.complete._u.bitmask_type.flag_seq;
  CU_ASSERT_EQ_FATAL (flag_seq->_length, 1);
  CU_ASSERT_EQ_FATAL (flag_seq->_maximum, flag_seq->_length);
  CU_ASSERT_NEQ_FATAL (flag_seq->_buffer, NULL);
  CU_ASSERT_NEQ_FATAL (flag_seq->_buffer[0].detail.ann_builtin, NULL);
  CU_ASSERT_NEQ_FATAL (flag_seq->_buffer[0].detail.ann_custom, NULL);
  flag_seq->_length = 0;
  ddsi_typeobj_fini_impl (&bitmask_object);
}

CU_Test (ddsc_typewrap, non_assignability_reason_member_path, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);

  struct ddsi_type rd_string = {0}, wr_string = {0};
  rd_string.xt.id.x._d = DDS_XTypes_TI_STRING8_SMALL;
  rd_string.xt.id.x._u.string_sdefn.bound = 4;
  rd_string.xt.kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE;
  rd_string.xt._d = DDS_XTypes_TK_STRING8;
  rd_string.xt._u.str8.bound = 4;
  wr_string.xt.id.x._d = DDS_XTypes_TI_STRING8_SMALL;
  wr_string.xt.id.x._u.string_sdefn.bound = 8;
  wr_string.xt.kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE;
  wr_string.xt._d = DDS_XTypes_TK_STRING8;
  wr_string.xt._u.str8.bound = 8;

  struct xt_struct_member rd_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &rd_string
  };
  struct xt_struct_member wr_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &wr_string
  };
  ddsrt_strlcpy (rd_member.detail.name, "payload", sizeof (rd_member.detail.name));
  ddsi_xt_get_namehash (rd_member.detail.name_hash, rd_member.detail.name);
  ddsrt_strlcpy (wr_member.detail.name, "payload", sizeof (wr_member.detail.name));
  ddsi_xt_get_namehash (wr_member.detail.name_hash, wr_member.detail.name);

  struct ddsi_type rd_struct = {0}, wr_struct = {0};
  init_test_hash_id (&rd_struct.xt.id, 18);
  rd_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  rd_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  rd_struct.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  rd_struct.xt._u.structure.members.length = 1;
  rd_struct.xt._u.structure.members.seq = &rd_member;
  init_test_hash_id (&wr_struct.xt.id, 19);
  wr_struct.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  wr_struct.xt._d = DDS_XTypes_TK_STRUCTURE;
  wr_struct.xt._u.structure.flags = DDS_XTypes_IS_MUTABLE;
  wr_struct.xt._u.structure.members.length = 1;
  wr_struct.xt._u.structure.members.seq = &wr_member;

  dds_type_consistency_enforcement_qospolicy_t tce = {
    .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION
  };
  struct ddsi_non_assignability_reason reason;
  CU_ASSERT (!ddsi_xt_is_assignable_from (gv, &rd_struct.xt, &wr_struct.xt, &tce, &reason, DDSI_NONASSIGN_REASON_DETAIL_PATH));
  CU_ASSERT_EQ (reason.code, DDSI_NONASSIGN_BOUND);
  CU_ASSERT (reason.detailed);
  CU_ASSERT (!reason.path_truncated);
  CU_ASSERT (strstr (reason.detail, "bounds are incompatible") != NULL);
  CU_ASSERT (strstr (reason.detail, "reader member payload[id=1]") != NULL);
  CU_ASSERT (strstr (reason.detail, "writer member payload[id=1]") != NULL);
  CU_ASSERT (strstr (reason.path, "reader .payload[id=1] <= writer .payload[id=1]") != NULL);
}

CU_Test (ddsc_typewrap, alias_base_validation, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type int32_type = { .xt = { ._d = DDS_XTypes_TK_INT32 } };
  struct ddsi_type base = {0}, base_alias = {0}, derived = {0};
  struct xt_struct_member base_member = {
    .id = 1,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &int32_type
  };
  struct xt_struct_member derived_member = {
    .id = 2,
    .flags = DDS_XTypes_TRY_CONSTRUCT1,
    .type = &int32_type
  };

  init_test_hash_id (&base.xt.id, 7);
  base.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  base.xt._d = DDS_XTypes_TK_STRUCTURE;
  base.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  base.xt._u.structure.members.length = 1;
  base.xt._u.structure.members.seq = &base_member;

  init_test_hash_id (&base_alias.xt.id, 8);
  base_alias.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  base_alias.xt._d = DDS_XTypes_TK_ALIAS;
  base_alias.xt._u.alias.related_type = &base;

  init_test_hash_id (&derived.xt.id, 9);
  derived.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  derived.xt._d = DDS_XTypes_TK_STRUCTURE;
  derived.xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  derived.xt._u.structure.base_type = &base_alias;
  derived.xt._u.structure.members.length = 1;
  derived.xt._u.structure.members.seq = &derived_member;

  CU_ASSERT_EQ (ddsi_xt_validate (gv, &derived), DDS_RETCODE_OK);

  /* A key of the derived type can contain an optional non-key member if its
     base supplies an explicit key. The alias can arrive before that base. */
  struct xt_struct_member key_member = {
    .id = 0, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_KEY, .type = &derived
  };
  struct ddsi_type key_owner = { .xt = {
    .kind = DDSI_TYPEID_KIND_COMPLETE, ._d = DDS_XTypes_TK_STRUCTURE,
    ._u.structure = { .flags = DDS_XTypes_IS_FINAL, .members = { .length = 1, .seq = &key_member } }
  } };
  derived_member.flags |= DDS_XTypes_IS_OPTIONAL;
  base.xt._d = DDS_XTypes_TK_NONE;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &key_owner), DDS_RETCODE_OK);
  base.xt._d = DDS_XTypes_TK_STRUCTURE;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &key_owner), DDS_RETCODE_BAD_PARAMETER);
  base_member.flags |= DDS_XTypes_IS_KEY;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &key_owner), DDS_RETCODE_OK);

  derived_member.id = base_member.id;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &derived), DDS_RETCODE_BAD_PARAMETER);

  derived_member.id = 2;
  base.state = DDSI_TYPE_RESOLVED;
  base.xt._u.structure.base_type = &int32_type;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &derived), DDS_RETCODE_BAD_PARAMETER);
}

CU_Test (ddsc_typewrap, deferred_discriminator_alias, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type enumeration = { .xt = { .kind = DDSI_TYPEID_KIND_COMPLETE } };
  struct ddsi_type alias = { .xt = {
    .kind = DDSI_TYPEID_KIND_COMPLETE, ._d = DDS_XTypes_TK_ALIAS, ._u.alias.related_type = &enumeration
  } };
  struct ddsi_type int32_type = { .xt = { ._d = DDS_XTypes_TK_INT32 } };
  int32_t label = 1;
  struct xt_union_member member = {
    .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &int32_type,
    .label_seq = { ._length = 1, ._buffer = &label }
  };
  struct ddsi_type un = { .xt = {
    .kind = DDSI_TYPEID_KIND_COMPLETE, ._d = DDS_XTypes_TK_UNION,
    ._u.union_type = { .flags = DDS_XTypes_IS_FINAL, .disc_type = &alias, .disc_flags = DDS_XTypes_TRY_CONSTRUCT1,
                       .members = { .length = 1, .seq = &member } }
  } };
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);
  struct xt_enum_literal literal = { .value = 0 };
  enumeration.xt._d = DDS_XTypes_TK_ENUM;
  enumeration.xt._u.enum_type = (struct xt_enum) {
    .flags = DDS_XTypes_IS_FINAL, .bit_bound = 8, .literals = { .length = 1, .seq = &literal }
  };
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_BAD_PARAMETER);
  label = literal.value;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);
}

CU_Test (ddsc_typewrap, deferred_validation_depth, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type integer = { .xt = { .kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE, ._d = DDS_XTypes_TK_INT32 } };
  const uint32_t count = 128;
  struct ddsi_type *chain = ddsrt_calloc (count, sizeof (*chain));
  for (uint32_t i = 0; i < count; i++)
  {
    init_test_hash_id (&chain[i].xt.id, (uint8_t) i);
    chain[i].xt.kind = DDSI_TYPEID_KIND_COMPLETE;
    if (i + 1 < count)
    {
      chain[i].state = DDSI_TYPE_PARTIAL_RESOLVED;
      chain[i].xt._d = DDS_XTypes_TK_ALIAS;
      chain[i].xt._u.alias.related_type = &chain[i + 1];
    }
  }
  /* The oldest dependent exceeds the path bound while the leaf is missing.
     As each dependency commits, validation only needs the next hash type. */
  CU_ASSERT_EQ (ddsi_xt_validate_for_resolution (gv, chain, false), DDS_RETCODE_OK);
  CU_ASSERT_EQ (ddsi_xt_validate (gv, chain), DDS_RETCODE_BAD_PARAMETER);
  chain[count - 1].xt._d = DDS_XTypes_TK_ALIAS;
  chain[count - 1].xt._u.alias.related_type = &integer;
  for (uint32_t i = count; i > 0; i--)
  {
    CU_ASSERT_EQ (ddsi_xt_validate (gv, &chain[i - 1]), DDS_RETCODE_OK);
    chain[i - 1].state = DDSI_TYPE_RESOLVED;
  }
  ddsrt_free (chain);
}

CU_Test (ddsc_typewrap, install_deep_partial_chain, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  const ddsi_typeid_t integer = { .x._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_TypeObject leaf_obj;
  struct DDS_XTypes_CompleteStructMember leaf_member;
  init_struct_dependency_typeobject (&leaf_obj, &leaf_member, "Leaf", "value", 1, &integer);
  ddsi_typeid_t child_id;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&leaf_obj, &child_id), DDS_RETCODE_OK);

  /* Retain the leaf's identifier but install its definition last. Each
     successive struct arrives with a deeper chain of partial dependencies. */
  struct ddsi_type *types[104] = { NULL }, *sequence = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  dds_return_t ret = ddsi_type_ref_id_locked (gv, &types[0], &child_id);
  for (size_t i = 1; ret == DDS_RETCODE_OK && i < sizeof (types) / sizeof (types[0]); i++)
  {
    char name[32];
    (void) snprintf (name, sizeof (name), "Nested%zu", i);
    struct DDS_XTypes_TypeObject obj;
    struct DDS_XTypes_CompleteStructMember member;
    init_struct_dependency_typeobject (&obj, &member, name, "child", 1, &child_id);
    if ((ret = ddsi_typeobj_get_hash_id (&obj, &child_id)) == DDS_RETCODE_OK &&
        (ret = ddsi_type_ref_id_locked (gv, &types[i], &child_id)) == DDS_RETCODE_OK)
      ret = ddsi_type_add_typeobj (gv, types[i], &obj);
  }
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    /* Plain collections are decoded by the new-type path. */
    const ddsi_typeid_t sequence_id = { .x = {
      ._d = DDS_XTypes_TI_PLAIN_SEQUENCE_SMALL, ._u.seq_sdefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT1 },
        .element_identifier = &child_id.x
      }
    } };
    ret = ddsi_type_ref_id_locked (gv, &sequence, &sequence_id);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
    if (ret == DDS_RETCODE_OK)
    {
      CU_ASSERT_EQ (sequence->state, DDSI_TYPE_PARTIAL_RESOLVED);
      CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[0], &leaf_obj), DDS_RETCODE_OK);
      CU_ASSERT_EQ (sequence->state, DDSI_TYPE_RESOLVED);
    }
  }
  ddsi_type_unref_locked (gv, sequence);
  for (size_t i = 0; i < sizeof (types) / sizeof (types[0]); i++)
    ddsi_type_unref_locked (gv, types[i]);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, invalid_dependency_state, .init = typewrap_init, .fini = typewrap_fini)
{
  struct DDS_XTypes_TypeObject invalid_dep_typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_ENUM,
      ._u.enumerated_type = {
        .enum_flags = DDS_XTypes_IS_FINAL,
        .header = { .common = { .bit_bound = 8 } }
      }
    }
  };
  ddsrt_strlcpy (invalid_dep_typeobj._u.complete._u.enumerated_type.header.detail.type_name, "InvalidDep",
      sizeof (invalid_dep_typeobj._u.complete._u.enumerated_type.header.detail.type_name));

  ddsi_typeid_t dep_typeid, parent_typeid, late_parent_typeid;
  dds_return_t ret = ddsi_typeobj_get_hash_id (&invalid_dep_typeobj, &dep_typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct DDS_XTypes_TypeObject parent_typeobj, late_parent_typeobj;
  struct DDS_XTypes_CompleteStructMember parent_member, late_parent_member;
  init_struct_dependency_typeobject (&parent_typeobj, &parent_member, "InvalidDepParent", "dep", 1, &dep_typeid);
  init_struct_dependency_typeobject (&late_parent_typeobj, &late_parent_member, "LateInvalidDepParent", "late_dep", 2, &dep_typeid);
  ret = ddsi_typeobj_get_hash_id (&parent_typeobj, &parent_typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  ret = ddsi_typeobj_get_hash_id (&late_parent_typeobj, &late_parent_typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *dep = NULL, *parent = NULL, *late_parent = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  ret = ddsi_type_ref_id_locked (gv, &dep, &dep_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  ret = ddsi_type_ref_id_locked (gv, &parent, &parent_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (dep != NULL && parent != NULL)
  {
    ret = ddsi_type_add_typeobj (gv, parent, &parent_typeobj);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
    CU_ASSERT_NEQ (parent->state, DDSI_TYPE_INVALID);

    ret = ddsi_type_add_typeobj (gv, dep, &invalid_dep_typeobj);
    CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT_EQ (dep->state, DDSI_TYPE_INVALID);
    CU_ASSERT_EQ (parent->state, DDSI_TYPE_INVALID);
  }

  ret = ddsi_type_ref_id_locked (gv, &late_parent, &late_parent_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (late_parent != NULL)
  {
    ret = ddsi_type_add_typeobj (gv, late_parent, &late_parent_typeobj);
    CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT_EQ (late_parent->state, DDSI_TYPE_INVALID);
  }
  if (late_parent != NULL)
    ddsi_type_unref_locked (gv, late_parent);
  if (parent != NULL)
    ddsi_type_unref_locked (gv, parent);
  if (dep != NULL)
    ddsi_type_unref_locked (gv, dep);
  ddsrt_mutex_unlock (&gv->typelib_lock);

  ddsi_typeid_fini (&late_parent_typeid);
  ddsi_typeid_fini (&parent_typeid);
  ddsi_typeid_fini (&dep_typeid);
}

CU_TheoryDataPoints (ddsc_typewrap, deferred_inherited_member_ids) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool base_first, bool member_pending), ddsc_typewrap, deferred_inherited_member_ids,
    .init = typewrap_init, .fini = typewrap_fini)
{
  enum { BASE, DERIVED, SIBLING, OUTER, NTYPES };
  const ddsi_typeid_t integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  struct DDS_XTypes_TypeObject objects[NTYPES];
  struct DDS_XTypes_CompleteStructMember members[NTYPES];
  ddsi_typeid_t ids[NTYPES];
  init_struct_dependency_typeobject (&objects[BASE], &members[BASE], "Base", "first", 1, &integer);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[BASE], &ids[BASE]), DDS_RETCODE_OK);

  /* Both derived types use the same base. Only one introduces a duplicate member id. */
  ddsi_typeid_t member_typeid = integer;
  if (member_pending)
    init_test_hash_id (&member_typeid, 42); /* This definition never arrives. */
  init_struct_dependency_typeobject (&objects[DERIVED], &members[DERIVED], "Duplicate", "second", 1, &member_typeid);
  objects[DERIVED]._u.complete._u.struct_type.header.base_type = ids[BASE].x;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[DERIVED], &ids[DERIVED]), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&objects[SIBLING], &members[SIBLING], "Distinct", "second", 2, &integer);
  objects[SIBLING]._u.complete._u.struct_type.header.base_type = ids[BASE].x;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[SIBLING], &ids[SIBLING]), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&objects[OUTER], &members[OUTER], "Outer", "child", 1, &ids[DERIVED]);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[OUTER], &ids[OUTER]), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *types[NTYPES];
  /* Create the genuine DERIVED -> BASE edge first through TypeInformation. */
  struct DDS_XTypes_TypeIdentifierWithSize advertised = { .type_id = ids[BASE].x };
  ddsi_typeinfo_t info = { .x.complete = {
    .typeid_with_size.type_id = ids[DERIVED].x, .dependent_typeid_count = 1,
    .dependent_typeids = { ._maximum = 1, ._length = 1, ._buffer = &advertised }
  } };
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_proxy (gv, &types[DERIVED], &info, DDSI_TYPEID_KIND_COMPLETE, NULL), DDS_RETCODE_OK);
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[BASE], &ids[BASE]), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[SIBLING], &ids[SIBLING]), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[OUTER], &ids[OUTER]), DDS_RETCODE_OK);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[OUTER], &objects[OUTER]), DDS_RETCODE_OK);
  if (base_first)
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[BASE], &objects[BASE]), DDS_RETCODE_OK);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[SIBLING], &objects[SIBLING]), DDS_RETCODE_OK);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[DERIVED], &objects[DERIVED]),
      base_first ? DDS_RETCODE_BAD_PARAMETER : DDS_RETCODE_OK);
  if (!base_first)
  {
    CU_ASSERT_EQ (types[OUTER]->state, DDSI_TYPE_PARTIAL_RESOLVED);
    CU_ASSERT_EQ (types[SIBLING]->state, DDSI_TYPE_PARTIAL_RESOLVED);
    CU_ASSERT_EQ (types[DERIVED]->state, DDSI_TYPE_PARTIAL_RESOLVED);
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[BASE], &objects[BASE]), DDS_RETCODE_OK);
  }
  CU_ASSERT_EQ (types[BASE]->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (types[SIBLING]->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (types[DERIVED]->state, DDSI_TYPE_INVALID);
  CU_ASSERT_EQ (types[OUTER]->state, DDSI_TYPE_INVALID);
  /* Neither a mismatched object nor a repeated definition can revive an invalid type. */
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[DERIVED], &objects[BASE]), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[DERIVED], &objects[DERIVED]), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (types[DERIVED]->state, DDSI_TYPE_INVALID);
  ddsrt_mutex_unlock (&gv->typelib_lock);
  struct ddsi_type *resolved;
  CU_ASSERT_EQ (ddsi_wait_for_type_resolved (gv, &ids[OUTER], (ddsrt_etime_t) { 0 }, &resolved, DDSI_TYPE_INCLUDE_DEPS, DDSI_TYPE_NO_REQUEST),
      DDS_RETCODE_BAD_PARAMETER);
#ifdef DDS_HAS_TYPE_DISCOVERY
  dds_typeobj_t *snapshot = NULL;
  CU_ASSERT_EQ (dds_get_typeobj (participant, &ids[DERIVED], 0, &snapshot), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (snapshot, NULL);
#endif
  for (size_t n = 0; n < NTYPES; n++)
    ddsi_type_unref (gv, types[n]);
}

CU_TheoryDataPoints (ddsc_typewrap, deferred_topic_key) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool disc_is_key, bool dependencies_first), ddsc_typewrap, deferred_topic_key,
    .init = typewrap_init, .fini = typewrap_fini)
{
  enum { MAP, UNION, KEY_MAP, KEY_UNION, OUTER, NTYPES };
  struct DDS_XTypes_TypeObject objects[NTYPES];
  ddsi_typeid_t ids[NTYPES];
  objects[MAP] = (struct DDS_XTypes_TypeObject) {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = { ._d = DDS_XTypes_TK_MAP, ._u.map_type = {
      .key.common = { .element_flags = DDS_XTypes_TRY_CONSTRUCT1, .type._d = DDS_XTypes_TK_INT32 },
      .element.common = { .element_flags = DDS_XTypes_TRY_CONSTRUCT1, .type._d = DDS_XTypes_TK_BYTE }
    } }
  };
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[MAP], &ids[MAP]), DDS_RETCODE_OK);

  /* The map is an ordinary union arm until its unkeyed union is used in a key. */
  struct DDS_XTypes_CompleteUnionMember arm = {
    .common = { .member_id = 1, .member_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_DEFAULT,
        .type_id = ids[MAP].x }, .detail.name = "payload"
  };
  objects[UNION] = (struct DDS_XTypes_TypeObject) {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = { ._d = DDS_XTypes_TK_UNION, ._u.union_type = {
      .union_flags = DDS_XTypes_IS_FINAL, .header.detail.type_name = "Choice",
      .discriminator.common = { .member_flags = DDS_XTypes_TRY_CONSTRUCT1 | (disc_is_key ? DDS_XTypes_IS_KEY : 0),
          .type_id._d = DDS_XTypes_TK_BOOLEAN },
      .member_seq = { ._length = 1, ._buffer = &arm }
    } }
  };
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[UNION], &ids[UNION]), DDS_RETCODE_OK);
  struct DDS_XTypes_CompleteStructMember map_key, union_key, outer_member;
  init_struct_dependency_typeobject (&objects[KEY_MAP], &map_key, "MapKey", "k", 1, &ids[MAP]);
  map_key.common.member_flags |= DDS_XTypes_IS_KEY;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[KEY_MAP], &ids[KEY_MAP]), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&objects[KEY_UNION], &union_key, "UnionKey", "k", 1, &ids[UNION]);
  union_key.common.member_flags |= DDS_XTypes_IS_KEY;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[KEY_UNION], &ids[KEY_UNION]), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&objects[OUTER], &outer_member, "Outer", "child", 1, &ids[KEY_UNION]);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[OUTER], &ids[OUTER]), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *types[NTYPES];
  ddsrt_mutex_lock (&gv->typelib_lock);
  for (size_t i = 0; i < NTYPES; i++)
    CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[i], &ids[i]), DDS_RETCODE_OK);
  bool installed[NTYPES] = { false };
  for (size_t step = 0; step < NTYPES; step++)
  {
    const size_t next = dependencies_first ? step : NTYPES - 1 - step;
    installed[next] = true;
    const bool illegal_union_key = !disc_is_key && installed[UNION] && installed[MAP] && installed[KEY_UNION];
    const bool invalid[NTYPES] = { false, false, installed[MAP], illegal_union_key, illegal_union_key };
    const bool ready[NTYPES] = { true, installed[MAP], installed[MAP], installed[MAP] && installed[UNION],
      installed[MAP] && installed[UNION] && installed[KEY_UNION] };
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[next], &objects[next]),
        invalid[next] ? DDS_RETCODE_BAD_PARAMETER : DDS_RETCODE_OK);
    for (size_t i = 0; i < NTYPES; i++)
    {
      if (!installed[i])
        CU_ASSERT_EQ (types[i]->state, DDSI_TYPE_UNRESOLVED);
      else if (invalid[i])
        CU_ASSERT_EQ (types[i]->state, DDSI_TYPE_INVALID);
      else
        CU_ASSERT_EQ (types[i]->state, ready[i] ? DDSI_TYPE_RESOLVED : DDSI_TYPE_PARTIAL_RESOLVED);
    }
  }
  for (size_t i = 0; i < NTYPES; i++)
    ddsi_type_unref_locked (gv, types[i]);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, diamond_install_order) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (uint32_t, 0, 1, 2, 3),
  CU_DataPoints (uint32_t, 0, 1, 2),
  CU_DataPoints (uint32_t, 0, 1)
};

CU_Theory ((bool duplicate, uint32_t first, uint32_t second, uint32_t third),
    ddsc_typewrap, diamond_install_order, .init = typewrap_init, .fini = typewrap_fini)
{
  enum { BASE, LEFT, RIGHT, ROOT, NTYPES };
  const ddsi_typeid_t integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  ddsi_typeid_t ids[NTYPES];
  struct DDS_XTypes_TypeObject objects[NTYPES];
  struct DDS_XTypes_CompleteStructMember members[NTYPES];
  init_struct_dependency_typeobject (&objects[BASE], &members[BASE], "DiamondBase", "value", 1, &integer);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[BASE], &ids[BASE]), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&objects[LEFT], &members[LEFT], "DiamondLeft", "left", duplicate ? 1 : 2, &integer);
  init_struct_dependency_typeobject (&objects[RIGHT], &members[RIGHT], "DiamondRight", "right", 2, &integer);
  for (uint32_t i = LEFT; i <= RIGHT; i++)
  {
    objects[i]._u.complete._u.struct_type.header.base_type = ids[BASE].x;
    CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[i], &ids[i]), DDS_RETCODE_OK);
  }
  /* Root inherits Right and has a field of type Left. Only Left can conflict
     with Base, so detecting the conflict must leave Right usable. */
  init_struct_dependency_typeobject (&objects[ROOT], &members[ROOT], "DiamondRoot", "child", 3, &ids[LEFT]);
  objects[ROOT]._u.complete._u.struct_type.header.base_type = ids[RIGHT].x;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[ROOT], &ids[ROOT]), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *types[NTYPES];
  ddsrt_mutex_lock (&gv->typelib_lock);
  for (uint32_t i = 0; i < NTYPES; i++)
  {
    CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[i], &ids[i]), DDS_RETCODE_OK);
    CU_ASSERT_EQ (types[i]->state, DDSI_TYPE_UNRESOLVED);
  }

  /* Choosing among the remaining 4, 3, 2 and 1 objects covers all 24 orders. */
  const uint32_t picks[NTYPES] = { first, second, third, 0 };
  uint32_t remaining[NTYPES] = { BASE, LEFT, RIGHT, ROOT };
  bool installed[NTYPES] = { false };
  for (uint32_t step = 0; step < NTYPES; step++)
  {
    const uint32_t next = remaining[picks[step]];
    remaining[picks[step]] = remaining[NTYPES - 1 - step];
    installed[next] = true;
    const bool conflict = duplicate && installed[BASE] && installed[LEFT];
    const bool deps_present[NTYPES] = {
      true, installed[BASE], installed[BASE], installed[BASE] && installed[LEFT] && installed[RIGHT]
    };
    const dds_return_t ret = ddsi_type_add_typeobj (gv, types[next], &objects[next]);
    CU_ASSERT_EQ (ret, (conflict && (next == LEFT || next == ROOT)) ? DDS_RETCODE_BAD_PARAMETER : DDS_RETCODE_OK);
    for (uint32_t i = 0; i < NTYPES; i++)
    {
      if (!installed[i])
        CU_ASSERT_EQ (types[i]->state, DDSI_TYPE_UNRESOLVED);
      else if (conflict && (i == LEFT || i == ROOT))
        CU_ASSERT_EQ (types[i]->state, DDSI_TYPE_INVALID);
      else
        CU_ASSERT_EQ (types[i]->state, deps_present[i] ? DDSI_TYPE_RESOLVED : DDSI_TYPE_PARTIAL_RESOLVED);
    }
  }
  for (uint32_t i = 0; i < NTYPES; i++)
    ddsi_type_unref_locked (gv, types[i]);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

static ddsrt_thread_local const struct ddsi_type *fail_after_type_resolved;
static ddsrt_thread_local bool keep_failing_validation;
static ddsrt_thread_local unsigned validation_failures;

static void *fail_inherited_member_ids_malloc (size_t size)
{
  /* One base member plus two derived members. Only fail the scratch
     allocation after the selected dependency has finished validation. */
  if (fail_after_type_resolved != NULL && fail_after_type_resolved->state == DDSI_TYPE_RESOLVED &&
      size == 3 * sizeof (DDS_XTypes_MemberId))
  {
    validation_failures++;
    if (!keep_failing_validation)
      fail_after_type_resolved = NULL;
    return NULL;
  }
  return malloc (size);
}

static void typewrap_validation_retry_init (void)
{
  ddsrt_set_allocator ((ddsrt_allocation_ops_t) { .malloc = fail_inherited_member_ids_malloc });
  typewrap_init ();
}

static void local_topic_validation_retry (bool fail_retry)
{
  const dds_topic_descriptor_t *base_desc = &TypeBuilderTypes_BaseBaseSample_desc;
  const dds_topic_descriptor_t *derived_desc = &TypeBuilderTypes_BaseSample_desc;
  dds_typeinfo_t *base_info = ddsi_typeinfo_deser (base_desc->type_information.data, base_desc->type_information.sz);
  dds_typeinfo_t *derived_info = ddsi_typeinfo_deser (derived_desc->type_information.data, derived_desc->type_information.sz);
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *base;
  ddsrt_mutex_lock (&gv->typelib_lock);
  const dds_return_t rc = ddsi_type_ref_id_locked (gv, &base, ddsi_typeinfo_complete_typeid (base_info));
  ddsrt_mutex_unlock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (rc, DDS_RETCODE_OK);

  /* Installing the base can succeed while validation of its derived type
     runs out of scratch space. Topic creation must finish that validation. */
  fail_after_type_resolved = base;
  keep_failing_validation = fail_retry;
  validation_failures = 0;
  dds_entity_t topic = dds_create_topic (participant, derived_desc, "LocalValidationRetry", NULL, NULL);
  fail_after_type_resolved = NULL;
  keep_failing_validation = false;
  CU_ASSERT_GEQ (validation_failures, fail_retry ? 2u : 1u);
  if (fail_retry)
  {
    CU_ASSERT_EQ (topic, DDS_RETCODE_OUT_OF_RESOURCES);
    topic = dds_create_topic (participant, derived_desc, "LocalValidationRetry", NULL, NULL);
  }
  CU_ASSERT_GT_FATAL (topic, 0);
  ddsrt_mutex_lock (&gv->typelib_lock);
  const struct ddsi_type *derived = ddsi_type_lookup_locked (gv, ddsi_typeinfo_complete_typeid (derived_info));
  CU_ASSERT (derived != NULL && derived->state == DDSI_TYPE_RESOLVED);
  ddsi_type_unref_locked (gv, base);
  ddsrt_mutex_unlock (&gv->typelib_lock);
  CU_ASSERT_EQ (dds_delete (topic), DDS_RETCODE_OK);
  dds_free_typeinfo (derived_info);
  dds_free_typeinfo (base_info);
}

CU_Test (ddsc_typewrap, local_topic_validation_retry, .init = typewrap_validation_retry_init, .fini = typewrap_allocator_fini)
{
  local_topic_validation_retry (false);
}

CU_Test (ddsc_typewrap, local_topic_validation_out_of_resources, .init = typewrap_validation_retry_init, .fini = typewrap_allocator_fini)
{
  local_topic_validation_retry (true);
}

struct validation_waiter {
  struct ddsi_domaingv *gv;
  const ddsi_typeid_t *id;
  ddsrt_etime_t deadline;
  struct ddsi_type *resolved;
  dds_return_t ret;
};

static uint32_t validation_wait (void *arg)
{
  struct validation_waiter *w = arg;
  w->ret = ddsi_wait_for_type_resolved (w->gv, w->id, w->deadline, &w->resolved, DDSI_TYPE_INCLUDE_DEPS, DDSI_TYPE_NO_REQUEST);
  return 0;
}

CU_TheoryDataPoints (ddsc_typewrap, retry_dependent_validation) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool wait_outer, bool wait_before_install), ddsc_typewrap, retry_dependent_validation,
    .init = typewrap_validation_retry_init, .fini = typewrap_allocator_fini)
{
  const ddsi_typeid_t integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  struct DDS_XTypes_TypeObject base_obj, derived_obj, outer_obj;
  struct DDS_XTypes_CompleteStructMember base_member, derived_members[2], outer_member;
  ddsi_typeid_t base_id, derived_id, outer_id;
  init_struct_dependency_typeobject (&base_obj, &base_member, "Base", "first", 1, &integer);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&base_obj, &base_id), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&derived_obj, derived_members, "Derived", "second", 2, &integer);
  derived_members[1] = derived_members[0];
  derived_members[1].common.member_id = 3;
  strcpy (derived_members[1].detail.name, "third");
  derived_obj._u.complete._u.struct_type.member_seq._maximum = 2;
  derived_obj._u.complete._u.struct_type.member_seq._length = 2;
  derived_obj._u.complete._u.struct_type.header.base_type = base_id.x;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&derived_obj, &derived_id), DDS_RETCODE_OK);
  init_struct_dependency_typeobject (&outer_obj, &outer_member, "Outer", "nested", 1, &derived_id);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&outer_obj, &outer_id), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *base, *derived, *outer;
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &base, &base_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &derived, &derived_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &outer, &outer_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, outer, &outer_obj), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, derived, &derived_obj), DDS_RETCODE_OK);
  struct validation_waiter w = { .gv = gv, .id = wait_outer ? &outer_id : &derived_id };
  ddsrt_thread_t thread = { 0 };
  if (wait_before_install)
  {
    struct ddsi_type *target = wait_outer ? outer : derived;
    const uint32_t refc = target->refc;
    w.deadline = ddsrt_etime_add_duration (ddsrt_time_elapsed (), DDS_SECS (2));
    ddsrt_threadattr_t attr;
    ddsrt_threadattr_init (&attr);
    CU_ASSERT_EQ_FATAL (ddsrt_thread_create (&thread, "type_wait", &attr, validation_wait, &w), DDS_RETCODE_OK);
    /* The waiter retains its target under typelib_lock before sleeping. */
    while (target->refc == refc && ddsrt_time_elapsed ().v < w.deadline.v)
    {
      ddsrt_mutex_unlock (&gv->typelib_lock);
      dds_sleepfor (DDS_MSECS (1));
      ddsrt_mutex_lock (&gv->typelib_lock);
    }
    CU_ASSERT_GT (target->refc, refc);
  }
  fail_after_type_resolved = base;
  const dds_return_t ret = ddsi_type_add_typeobj (gv, base, &base_obj);
  const bool allocation_failed = fail_after_type_resolved == NULL;
  fail_after_type_resolved = NULL;
  CU_ASSERT (allocation_failed);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (base->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (derived->state, DDSI_TYPE_PARTIAL_RESOLVED);
  CU_ASSERT_EQ (outer->state, DDSI_TYPE_PARTIAL_RESOLVED);
  ddsrt_mutex_unlock (&gv->typelib_lock);

  if (wait_before_install)
  {
    CU_ASSERT_EQ_FATAL (ddsrt_thread_join (thread, NULL), DDS_RETCODE_OK);
  }
  else
    (void) validation_wait (&w);
  CU_ASSERT_EQ (w.ret, DDS_RETCODE_OK);
  CU_ASSERT_EQ (w.resolved, wait_outer ? outer : derived);
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ (derived->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (outer->state, DDSI_TYPE_RESOLVED);
  ddsi_type_unref_locked (gv, w.resolved);
  ddsi_type_unref_locked (gv, outer);
  ddsi_type_unref_locked (gv, derived);
  ddsi_type_unref_locked (gv, base);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, validate_partial_after_promotion, .init = typewrap_validation_retry_init, .fini = typewrap_allocator_fini)
{
  enum { BASE, INNER, ARM, MISSING, PARENT, NTYPES };
  const char *const names[] = { "Base", "Inner", "Arm", "Missing" };
  const ddsi_typeid_t integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  struct DDS_XTypes_TypeObject objects[NTYPES];
  struct DDS_XTypes_CompleteStructMember members[PARENT], parent_members[2];
  ddsi_typeid_t ids[NTYPES];
  const ddsi_typeid_t *child = &integer;
  for (size_t i = 0; i < PARENT; i++)
  {
    init_struct_dependency_typeobject (&objects[i], &members[i], names[i], "value", 1, child);
    CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[i], &ids[i]), DDS_RETCODE_OK);
    child = &ids[i];
  }

  /* Parent reaches Base directly by inheritance and indirectly through Arm
     and Inner. Its other member keeps it partial throughout Base's install. */
  init_struct_dependency_typeobject (&objects[PARENT], parent_members, "Parent", "arm", 2, &ids[ARM]);
  parent_members[1] = parent_members[0];
  parent_members[1].common.member_id = 3;
  parent_members[1].common.member_type_id = ids[MISSING].x;
  strcpy (parent_members[1].detail.name, "pending");
  objects[PARENT]._u.complete._u.struct_type.header.base_type = ids[BASE].x;
  objects[PARENT]._u.complete._u.struct_type.member_seq._length = 2;
  objects[PARENT]._u.complete._u.struct_type.member_seq._maximum = 2;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&objects[PARENT], &ids[PARENT]), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *types[NTYPES];
  ddsrt_mutex_lock (&gv->typelib_lock);
  for (size_t i = 0; i < NTYPES; i++)
    CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &types[i], &ids[i]), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, types[PARENT], &objects[PARENT]), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, types[ARM], &objects[ARM]), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, types[INNER], &objects[INNER]), DDS_RETCODE_OK);

  /* Observe the parent's provisional validation after the longer arm resolves.
     Only Parent has three member IDs to check. */
  fail_after_type_resolved = types[ARM];
  const dds_return_t ret = ddsi_type_add_typeobj (gv, types[BASE], &objects[BASE]);
  const bool allocation_failed = fail_after_type_resolved == NULL;
  fail_after_type_resolved = NULL;
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT (allocation_failed);
  CU_ASSERT_EQ (types[ARM]->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (types[PARENT]->state, DDSI_TYPE_PARTIAL_RESOLVED);
  CU_ASSERT (types[PARENT]->retry_validation);

  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, types[MISSING], &objects[MISSING]), DDS_RETCODE_OK);
  CU_ASSERT_EQ (types[PARENT]->state, DDSI_TYPE_RESOLVED);
  for (size_t i = 0; i < NTYPES; i++)
    ddsi_type_unref_locked (gv, types[i]);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, advertised_only_dependency, .init = typewrap_init, .fini = typewrap_fini)
{
  const ddsi_typeid_t integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  struct DDS_XTypes_TypeObject parent_obj, extra_obj;
  struct DDS_XTypes_CompleteStructMember parent_member, extra_member;
  init_struct_dependency_typeobject (&parent_obj, &parent_member, "Simple", "value", 1, &integer);
  init_struct_dependency_typeobject (&extra_obj, &extra_member, "InvalidExtra", "value", 1, &integer);
  extra_obj._u.complete._u.struct_type.struct_flags = 0;
  ddsi_typeid_t parent_id, extra_id;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&parent_obj, &parent_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&extra_obj, &extra_id), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *parent, *extra, *proxy;
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &parent, &parent_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &extra, &extra_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_add_typeobj (gv, parent, &parent_obj), DDS_RETCODE_OK);
  CU_ASSERT_EQ (parent->state, DDSI_TYPE_RESOLVED);
  ddsrt_mutex_unlock (&gv->typelib_lock);

  struct DDS_XTypes_TypeIdentifierWithSize advertised = { .type_id = extra_id.x };
  ddsi_typeinfo_t info = { .x.complete = {
    .typeid_with_size.type_id = parent_id.x, .dependent_typeid_count = 1,
    .dependent_typeids = { ._maximum = 1, ._length = 1, ._buffer = &advertised }
  } };
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_proxy (gv, &proxy, &info, DDSI_TYPEID_KIND_COMPLETE, NULL), DDS_RETCODE_OK);
  CU_ASSERT_EQ (proxy, parent);
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ (parent->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, extra, &extra_obj), DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (extra->state, DDSI_TYPE_INVALID);
  CU_ASSERT_EQ (parent->state, DDSI_TYPE_RESOLVED);
  ddsi_type_unref_locked (gv, proxy);
  ddsrt_mutex_unlock (&gv->typelib_lock);

  CU_ASSERT_EQ (ddsi_type_ref_proxy (gv, &proxy, &info, DDSI_TYPEID_KIND_COMPLETE, NULL), DDS_RETCODE_BAD_PARAMETER);
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ (parent->state, DDSI_TYPE_RESOLVED);
  ddsi_type_unref_locked (gv, parent);
  ddsi_type_unref_locked (gv, extra);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

static void init_scc_typeid (ddsi_typeid_t *typeid, int32_t length, int32_t index)
{
  memset (typeid, 0, sizeof (*typeid));
  typeid->x._d = DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT;
  typeid->x._u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_COMPLETE;
  typeid->x._u.sc_component_id.sc_component_id._u.hash[0] = 1;
  typeid->x._u.sc_component_id.scc_length = length;
  typeid->x._u.sc_component_id.scc_index = index;
}

static void fill_equivalence_hash (DDS_XTypes_EquivalenceHash hash, uint8_t seed)
{
  for (size_t n = 0; n < sizeof (DDS_XTypes_EquivalenceHash); n++)
    hash[n] = (uint8_t) (seed + n);
}

struct scc_suffix_closure_case {
  ddsi_typeid_t scc_typeid;
  ddsi_typeid_t first_path_typeid;
  ddsi_typeid_t missed_side_typeid;
  struct DDS_XTypes_PlainCollectionHeader collection_header;
  DDS_XTypes_SBound missed_side_bound;
  struct DDS_XTypes_TypeIdentifier first_path_identifier;
  struct DDS_XTypes_TypeIdentifier missed_side_identifier;
  struct DDS_XTypes_TypeIdentifier branch_map_identifier;
  ddsi_typeid_t member_typeid;
  struct DDS_XTypes_CompleteStructMember member;
  struct DDS_XTypes_TypeObject typeobj;
  DDS_XTypes_TypeIdentifierTypeObjectPair pair;
  dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair pairseq;
};

static void init_scc_suffix_closure_case (struct scc_suffix_closure_case *c)
{
  memset (c, 0, sizeof (*c));
  init_scc_typeid (&c->scc_typeid, 1, 1);
  memset (c->scc_typeid.x._u.sc_component_id.sc_component_id._u.hash, 0,
          sizeof (c->scc_typeid.x._u.sc_component_id.sc_component_id._u.hash));

  const uint16_t collection_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_EXTERNAL;
  c->collection_header = (struct DDS_XTypes_PlainCollectionHeader) {
    .equiv_kind = DDS_XTypes_EK_COMPLETE,
    .element_flags = collection_flags
  };
  c->first_path_identifier = (struct DDS_XTypes_TypeIdentifier) {
    ._d = DDS_XTypes_TI_PLAIN_SEQUENCE_SMALL,
    ._u.seq_sdefn = {
      .header = c->collection_header,
      .bound = 1,
      .element_identifier = &c->scc_typeid.x
    }
  };
  c->first_path_typeid = (ddsi_typeid_t) { .x = c->first_path_identifier };
  c->missed_side_bound = 1;
  c->missed_side_identifier = (struct DDS_XTypes_TypeIdentifier) {
    ._d = DDS_XTypes_TI_PLAIN_ARRAY_SMALL,
    ._u.array_sdefn = {
      .header = c->collection_header,
      .array_bound_seq = {
        ._maximum = 1,
        ._length = 1,
        ._buffer = &c->missed_side_bound,
        ._release = false
      },
      .element_identifier = &c->scc_typeid.x
    }
  };
  c->missed_side_typeid = (ddsi_typeid_t) { .x = c->missed_side_identifier };
  c->branch_map_identifier = (struct DDS_XTypes_TypeIdentifier) {
    ._d = DDS_XTypes_TI_PLAIN_MAP_LARGE,
    ._u.map_ldefn = {
      .header = c->collection_header,
      .bound = 1,
      .element_identifier = &c->first_path_identifier,
      .key_flags = collection_flags,
      .key_identifier = &c->missed_side_identifier
    }
  };
  c->member_typeid = (ddsi_typeid_t) { .x = c->branch_map_identifier };

  init_struct_dependency_typeobject (&c->typeobj, &c->member, "SccSuffixClosure", "value", 1, &c->member_typeid);

  DDS_XTypes_EquivalenceHash hash;
  dds_return_t ret = ddsi_typeobj_get_scc_hash (hash, &c->typeobj, 1);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  memcpy (c->scc_typeid.x._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));

  c->pair = (DDS_XTypes_TypeIdentifierTypeObjectPair) {
    .type_identifier = c->scc_typeid.x,
    .type_object = c->typeobj
  };
  c->pairseq = (dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair) {
    ._maximum = 1,
    ._length = 1,
    ._buffer = &c->pair,
    ._release = false
  };
}

struct typeid_compare_case {
  const char *name;
  const ddsi_typeid_t *low;
  const ddsi_typeid_t *mid;
  const ddsi_typeid_t *high;
};

static int cmp_sign (int cmp)
{
  return (cmp > 0) - (cmp < 0);
}

static void assert_cmp_sign (const char *name, int actual, int expected)
{
  const int actual_sign = cmp_sign (actual);
  if (actual_sign != expected)
    tprintf ("typeid compare law %s: got sign %d from %d, expected %d\n",
             name, actual_sign, actual, expected);
  CU_ASSERT_EQ (actual_sign, expected);
}

static void assert_typeid_compare_laws (const struct typeid_compare_case *c)
{
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->low, c->low), 0);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->mid, c->mid), 0);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->high, c->high), 0);

  assert_cmp_sign (c->name, ddsi_typeid_compare (c->low, c->mid), -1);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->mid, c->low), 1);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->mid, c->high), -1);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->high, c->mid), 1);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->low, c->high), -1);
  assert_cmp_sign (c->name, ddsi_typeid_compare (c->high, c->low), 1);
}

CU_Test (ddsc_typewrap, scc_identifier_hashes_slot_and_component_identity)
{
  ddsi_typeid_t slot1, slot2, different_length, different_component;
  init_scc_typeid (&slot1, 2, 1);
  fill_equivalence_hash (slot1.x._u.sc_component_id.sc_component_id._u.hash, 0x10);
  slot2 = slot1;
  slot2.x._u.sc_component_id.scc_index = 2;
  different_length = slot1;
  different_length.x._u.sc_component_id.scc_length = 3;
  different_component = slot1;
  different_component.x._u.sc_component_id.sc_component_id._u.hash[0] ^= 0x80;

  CU_ASSERT_NEQ (ddsi_typeid_compare (&slot1, &slot2), 0);
  CU_ASSERT_NEQ (ddsi_typeid_hash (&slot1), ddsi_typeid_hash (&slot2));
  CU_ASSERT (ddsi_type_scc_id_same_component_impl (
    &slot1.x._u.sc_component_id, &slot2.x._u.sc_component_id));
  CU_ASSERT_EQ (ddsi_type_scc_id_component_hash_impl (&slot1.x._u.sc_component_id),
                ddsi_type_scc_id_component_hash_impl (&slot2.x._u.sc_component_id));

  CU_ASSERT (!ddsi_type_scc_id_same_component_impl (
    &slot1.x._u.sc_component_id, &different_length.x._u.sc_component_id));
  CU_ASSERT (!ddsi_type_scc_id_same_component_impl (
    &slot1.x._u.sc_component_id, &different_component.x._u.sc_component_id));
}

CU_Test (ddsc_typewrap, equivalence_hash_getter_handles_scc_identifier)
{
  ddsi_typeid_t scc_typeid;
  DDS_XTypes_EquivalenceHash expected_scc_hash, actual_hash;
  init_scc_typeid (&scc_typeid, 2, 1);
  fill_equivalence_hash (expected_scc_hash, 0x20);
  memcpy (scc_typeid.x._u.sc_component_id.sc_component_id._u.hash,
          expected_scc_hash, sizeof (expected_scc_hash));
  ddsi_typeid_get_equivalence_hash (&scc_typeid, &actual_hash);
  CU_ASSERT_MEMEQ (&actual_hash, sizeof (actual_hash), &expected_scc_hash, sizeof (expected_scc_hash));

  ddsi_typeid_t complete_typeid = { .x = { ._d = DDS_XTypes_EK_COMPLETE } };
  DDS_XTypes_EquivalenceHash expected_complete_hash;
  fill_equivalence_hash (expected_complete_hash, 0x40);
  memcpy (complete_typeid.x._u.equivalence_hash,
          expected_complete_hash, sizeof (expected_complete_hash));
  ddsi_typeid_get_equivalence_hash (&complete_typeid, &actual_hash);
  CU_ASSERT_MEMEQ (&actual_hash, sizeof (actual_hash), &expected_complete_hash, sizeof (expected_complete_hash));
}

CU_Test (ddsc_typewrap, scc_identifier_bounds, .init = typewrap_init, .fini = typewrap_fini)
{
  ddsi_typeid_t typeid;
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type = NULL;

  ddsrt_mutex_lock (&gv->typelib_lock);
  init_scc_typeid (&typeid, 0, 1);
  const dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair pairs = { 0 };
  bool complete = true;
  dds_return_t ret = ddsi_type_add_scc_typeobjs_locked (gv, &pairs, &typeid.x, false, &complete);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT (!complete);

  init_scc_typeid (&typeid, 1, 2);
  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (type, NULL);

  init_scc_typeid (&typeid, 101, 1);
  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (type, NULL);

  init_scc_typeid (&typeid, 2, 1);
  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ_FATAL (type, NULL);
  CU_ASSERT_NEQ_FATAL (type->scc, NULL);
  CU_ASSERT_EQ (type->scc->n_wire_types, 2);
  CU_ASSERT_FATAL (type->scc->types[0] == type);
  CU_ASSERT_EQ (type->scc->types[1], NULL);

  struct DDS_XTypes_CompleteStructMember member;
  struct DDS_XTypes_TypeObject typeobj;
  const ddsi_typeid_t int32_typeid = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  init_struct_dependency_typeobject (&typeobj, &member, "IncompleteScc", "value", 1, &int32_typeid);
  ret = ddsi_type_add_typeobj (gv, type, &typeobj);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT_EQ (type->state, DDSI_TYPE_UNRESOLVED);

  ddsi_type_unref_locked (gv, type);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, scc_component_must_be_strongly_connected, .init = typewrap_init, .fini = typewrap_fini)
{
  const ddsi_typeid_t int32_typeid = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  ddsi_typeid_t scc_ref_typeid = {
    .x = {
      ._d = DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT,
      ._u.sc_component_id = {
        .sc_component_id = { ._d = DDS_XTypes_EK_COMPLETE },
        .scc_length = 2,
        .scc_index = 2
      }
    }
  };
  struct DDS_XTypes_CompleteStructMember member_a, member_b;
  struct DDS_XTypes_TypeObject typeobjs[2];
  init_struct_dependency_typeobject (&typeobjs[0], &member_a, "SccButNotStrongA", "next", 1, &scc_ref_typeid);
  init_struct_dependency_typeobject (&typeobjs[1], &member_b, "SccButIndependentB", "value", 1, &int32_typeid);

  DDS_XTypes_EquivalenceHash hash;
  dds_return_t ret = ddsi_typeobj_get_scc_hash (hash, typeobjs, 2);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
  memcpy (member_a.common.member_type_id._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));

  DDS_XTypes_TypeIdentifierTypeObjectPair pairs[2] = { 0 };
  dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair pairseq = {
    ._maximum = 2,
    ._length = 2,
    ._buffer = pairs,
    ._release = false
  };
  for (uint32_t n = 0; n < 2; n++)
  {
    pairs[n].type_identifier._d = DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT;
    pairs[n].type_identifier._u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_COMPLETE;
    memcpy (pairs[n].type_identifier._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));
    pairs[n].type_identifier._u.sc_component_id.scc_length = 2;
    pairs[n].type_identifier._u.sc_component_id.scc_index = (int32_t) n + 1;
    pairs[n].type_object = typeobjs[n];
  }

  struct ddsi_domaingv *gv = get_domaingv (participant);
  bool complete = false;
  ddsrt_mutex_lock (&gv->typelib_lock);
  ret = ddsi_type_add_scc_typeobjs_locked (gv, &pairseq, &pairs[0].type_identifier, true, &complete);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  CU_ASSERT (!complete);
  CU_ASSERT_EQ (ddsi_type_lookup_locked_impl (gv, &pairs[0].type_identifier), NULL);
  CU_ASSERT_EQ (ddsi_type_lookup_locked_impl (gv, &pairs[1].type_identifier), NULL);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, mismatching_typeid_dependencies) = {
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool cycle), ddsc_typewrap, mismatching_typeid_dependencies, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  ddsi_typeid_t a_id, b_id, integer = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  init_test_hash_id (&a_id, 1);
  init_test_hash_id (&b_id, 2);
  struct DDS_XTypes_TypeObject a_obj, b_obj;
  struct DDS_XTypes_CompleteStructMember a_member, b_member;
  init_struct_dependency_typeobject (&a_obj, &a_member, "A", "b", 1, &b_id);
  init_struct_dependency_typeobject (&b_obj, &b_member, "B", "value", 1, cycle ? &a_id : &integer);
  b_member.common.member_flags |= DDS_XTypes_IS_OPTIONAL;

  ddsrt_mutex_lock (&gv->typelib_lock);
  const bool saved = gv->config.allow_mismatching_typeid;
  gv->config.allow_mismatching_typeid = true;
  struct ddsi_type *a, *b;
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &a, &a_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &b, &b_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, a, &a_obj), DDS_RETCODE_OK);
  CU_ASSERT_EQ (a->state, DDSI_TYPE_PARTIAL_RESOLVED);
  CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, b, &b_obj), cycle ? DDS_RETCODE_BAD_PARAMETER : DDS_RETCODE_OK);
  CU_ASSERT_EQ (a->state, cycle ? DDSI_TYPE_INVALID : DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (b->state, a->state);
  ddsi_type_unref_locked (gv, a);
  ddsi_type_unref_locked (gv, b);
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
  gv->config.allow_mismatching_typeid = saved;
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, scc_import_closes_suffix_cycles) = {
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool allow_mismatching_typeid), ddsc_typewrap, scc_import_closes_suffix_cycles, .init = typewrap_init, .fini = typewrap_fini)
{
  struct scc_suffix_closure_case c;
  init_scc_suffix_closure_case (&c);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type = NULL;
  struct ddsi_type *first_path_type = NULL;
  struct ddsi_type *missed_side_type = NULL;
  bool complete = false;
  ddsrt_mutex_lock (&gv->typelib_lock);
  const bool saved = gv->config.allow_mismatching_typeid;
  gv->config.allow_mismatching_typeid = allow_mismatching_typeid;
  dds_return_t ret = ddsi_type_ref_id_locked (gv, &type, &c.scc_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (type, NULL);
  ret = ddsi_type_ref_id_locked (gv, &first_path_type, &c.first_path_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (first_path_type, NULL);
  ret = ddsi_type_ref_id_locked (gv, &missed_side_type, &c.missed_side_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (missed_side_type, NULL);
  if (first_path_type != NULL)
  {
    /* Pre-creating the side branches should only install branch -> SCC; if
       either is already in the SCC, the import below no longer tests suffix
       closure from the branch-map dependency. */
    CU_ASSERT_EQ (first_path_type->scc, NULL);
  }
  if (missed_side_type != NULL)
    CU_ASSERT_EQ (missed_side_type->scc, NULL);
  if (type != NULL && first_path_type != NULL && missed_side_type != NULL)
  {
    ret = ddsi_type_add_scc_typeobjs_locked (gv, &c.pairseq, &c.pair.type_identifier, true, &complete);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
    CU_ASSERT_EQ (complete, true);
    CU_ASSERT_NEQ (type->scc, NULL);
    if (type->scc != NULL)
      CU_ASSERT_EQ (type->scc->n_types, 4u);
  }
  ddsi_type_unref_locked (gv, missed_side_type);
  ddsi_type_unref_locked (gv, first_path_type);
  ddsi_type_unref_locked (gv, type);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typelib), true);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typedeps), true);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typedeps_reverse), true);
  gv->config.allow_mismatching_typeid = saved;
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, scc_import_rolls_back_suffix_cycle_on_realloc_failure, .init = typewrap_init, .fini = typewrap_fini)
{
  struct scc_suffix_closure_case c;
  init_scc_suffix_closure_case (&c);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type = NULL;
  struct ddsi_type *first_path_type = NULL;
  struct ddsi_type *missed_side_type = NULL;
  bool complete = false;
  ddsrt_mutex_lock (&gv->typelib_lock);
  dds_return_t ret = ddsi_type_ref_id_locked (gv, &type, &c.scc_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (type, NULL);
  ret = ddsi_type_ref_id_locked (gv, &first_path_type, &c.first_path_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (first_path_type, NULL);
  ret = ddsi_type_ref_id_locked (gv, &missed_side_type, &c.missed_side_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  CU_ASSERT_NEQ (missed_side_type, NULL);
  if (first_path_type != NULL)
  {
    /* Pre-creating the side branches should only install branch -> SCC; if
       either is already in the SCC, the import below no longer tests suffix
       closure from the branch-map dependency. */
    CU_ASSERT_EQ (first_path_type->scc, NULL);
  }
  if (missed_side_type != NULL)
    CU_ASSERT_EQ (missed_side_type->scc, NULL);
  if (type != NULL && first_path_type != NULL && missed_side_type != NULL)
  {
    CU_ASSERT_NEQ (type->scc, NULL);
    if (type->scc != NULL)
      CU_ASSERT_EQ (type->scc->n_types, 1u);

    install_realloc_failure (4 * sizeof (struct ddsi_type *));
    ret = ddsi_type_add_scc_typeobjs_locked (gv, &c.pairseq, &c.pair.type_identifier, true, &complete);
    restore_allocator ();

    CU_ASSERT_EQ (ret, DDS_RETCODE_OUT_OF_RESOURCES);
    CU_ASSERT_EQ (complete, true);
    CU_ASSERT_NEQ (type->scc, NULL);
    if (type->scc != NULL)
    {
      CU_ASSERT_EQ (type->scc->n_types, 1u);
      CU_ASSERT_EQ (type->scc->types[0], type);
    }
    CU_ASSERT_EQ (type->state, DDSI_TYPE_UNRESOLVED);
    ret = ddsi_type_add_scc_typeobjs_locked (gv, &c.pairseq, &c.pair.type_identifier, true, &complete);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
    CU_ASSERT_EQ (type->state, DDSI_TYPE_RESOLVED);
  }
  ddsi_type_unref_locked (gv, missed_side_type);
  ddsi_type_unref_locked (gv, first_path_type);
  ddsi_type_unref_locked (gv, type);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typelib), true);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typedeps), true);
  CU_ASSERT_EQ (ddsrt_avl_is_empty (&gv->typedeps_reverse), true);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, ref_id_owns_reference) = {
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool collection), ddsc_typewrap, ref_id_owns_reference, .init = typewrap_init, .fini = typewrap_fini)
{
  struct DDS_XTypes_TypeIdentifier int32_id = { ._d = DDS_XTypes_TK_INT32 };
  ddsi_typeid_t id = { .x = int32_id };
  if (collection)
  {
    id.x._d = DDS_XTypes_TI_PLAIN_SEQUENCE_SMALL;
    id.x._u.seq_sdefn = (struct DDS_XTypes_PlainSequenceSElemDefn) {
      .header = { .equiv_kind = DDS_XTypes_EK_BOTH, .element_flags = DDS_XTypes_TRY_CONSTRUCT1 },
      .bound = 1,
      .element_identifier = &int32_id
    };
  }
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *type, *again;
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &type, &id), DDS_RETCODE_OK);
  CU_ASSERT_EQ (type->refc, 1);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &again, &id), DDS_RETCODE_OK);
  CU_ASSERT_EQ (again, type);
  CU_ASSERT_EQ (type->refc, 2);
  /* A NULL output still acquires a reference, as required by this API. */
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, NULL, &id), DDS_RETCODE_OK);
  CU_ASSERT_EQ (type->refc, 3);
  ddsi_type_unref_locked (gv, type);
  ddsi_type_unref_locked (gv, again);
  CU_ASSERT_EQ (type->refc, 1);
  ddsi_type_unref_locked (gv, type);
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, scc_new_type_ownership) = {
  CU_DataPoints (uint8_t, DDS_XTypes_EK_MINIMAL, DDS_XTypes_EK_COMPLETE),
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((uint8_t kind, bool keep_sibling, bool fail_second_slot), ddsc_typewrap, scc_new_type_ownership,
    .init = typewrap_init, .fini = typewrap_fini)
{
  ddsi_typeid_t ids[2];
  struct DDS_XTypes_TypeObject objects[2] = { 0 };
  struct DDS_XTypes_CompleteStructMember complete_members[2] = { 0 };
  struct DDS_XTypes_MinimalStructMember minimal_members[2] = { 0 };
  for (uint32_t n = 0; n < 2; n++)
  {
    init_scc_typeid (&ids[n], 2, (int32_t) n + 1);
    ids[n].x._u.sc_component_id.sc_component_id._d = kind;
    memset (ids[n].x._u.sc_component_id.sc_component_id._u.hash, 0, sizeof (DDS_XTypes_EquivalenceHash));
  }
  for (uint32_t n = 0; n < 2; n++)
  {
    const uint16_t flags = (n == 1 && fail_second_slot) ? 0 : DDS_XTypes_IS_FINAL;
    struct DDS_XTypes_CommonStructMember common = {
      .member_id = n,
      .member_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_EXTERNAL,
      .member_type_id = ids[1 - n].x
    };
    complete_members[n].common = minimal_members[n].common = common;
    strcpy (complete_members[n].detail.name, "next");
    ddsi_xt_get_namehash (minimal_members[n].detail.name_hash, "next");
    objects[n]._d = kind;
    if (kind == DDS_XTypes_EK_COMPLETE)
    {
      objects[n]._u.complete._d = DDS_XTypes_TK_STRUCTURE;
      objects[n]._u.complete._u.struct_type.struct_flags = flags;
      snprintf (objects[n]._u.complete._u.struct_type.header.detail.type_name,
                sizeof (objects[n]._u.complete._u.struct_type.header.detail.type_name), "OwnedScc%u", n);
      objects[n]._u.complete._u.struct_type.member_seq._length = 1;
      objects[n]._u.complete._u.struct_type.member_seq._buffer = &complete_members[n];
    }
    else
    {
      objects[n]._u.minimal._d = DDS_XTypes_TK_STRUCTURE;
      objects[n]._u.minimal._u.struct_type.struct_flags = flags;
      objects[n]._u.minimal._u.struct_type.member_seq._length = 1;
      objects[n]._u.minimal._u.struct_type.member_seq._buffer = &minimal_members[n];
    }
  }
  DDS_XTypes_EquivalenceHash hash;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_scc_hash (hash, objects, 2), DDS_RETCODE_OK);
  DDS_XTypes_TypeIdentifierTypeObjectPair pairs[2];
  for (uint32_t n = 0; n < 2; n++)
  {
    memcpy (ids[n].x._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));
    memcpy (complete_members[n].common.member_type_id._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));
    memcpy (minimal_members[n].common.member_type_id._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));
    pairs[n] = (DDS_XTypes_TypeIdentifierTypeObjectPair) { .type_identifier = ids[n].x, .type_object = objects[n] };
  }
  dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair pairseq = { ._length = 2, ._buffer = pairs };
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *sibling = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  if (keep_sibling)
    CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &sibling, &ids[1]), DDS_RETCODE_OK);
  for (uint32_t attempt = 0; attempt < 2; attempt++)
  {
    bool complete = false;
    const dds_return_t expected = fail_second_slot ? DDS_RETCODE_BAD_PARAMETER : DDS_RETCODE_OK;
    CU_ASSERT_EQ_FATAL (ddsi_type_add_scc_typeobjs_locked (gv, &pairseq, &ids[0].x, true, &complete), expected);
    CU_ASSERT (complete);
    if (fail_second_slot)
    {
      /* The first slot was successfully constructed before the second failed.
         Its construction reference must be released after unwinding the cycle. */
      CU_ASSERT_EQ (ddsi_type_lookup_locked (gv, &ids[0]), NULL);
      CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
      CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
      if (keep_sibling)
      {
        CU_ASSERT_EQ (sibling->refc, 1);
        CU_ASSERT_EQ (sibling->state, DDSI_TYPE_INVALID);
        CU_ASSERT (!sibling->scc->active);
        CU_ASSERT_EQ (sibling->scc->types[0], NULL);
        CU_ASSERT_EQ (sibling->scc->types[1], sibling);
      }
      else
        CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
    }
    else if (keep_sibling)
    {
      struct ddsi_type *type = ddsi_type_lookup_locked (gv, &ids[0]);
      CU_ASSERT_NEQ_FATAL (type, NULL);
      CU_ASSERT_EQ (type->scc, sibling->scc);
      CU_ASSERT (type->scc->active);
      CU_ASSERT_EQ (type->refc, 0);
      CU_ASSERT_EQ (sibling->refc, 0);
      CU_ASSERT_EQ (type->scc->refc, 1);
      if (kind == DDS_XTypes_EK_COMPLETE)
      {
        /* Export twice to cover creating and reusing the minimal SCC cache.
           Only the cache and the returned reference should own that SCC. */
        struct ddsi_typeinfo info;
        struct ddsi_type *minimal;
        CU_ASSERT_EQ_FATAL (ddsi_type_get_typeinfo_locked (gv, type, &info, &minimal), DDS_RETCODE_OK);
        CU_ASSERT (minimal->scc->active);
        CU_ASSERT_EQ (minimal->scc->refc, 2);
        CU_ASSERT_EQ (type->scc->refc, 2);
        ddsi_typeinfo_fini (&info);
        ddsi_type_unref_locked (gv, minimal);
        ddsi_type_unref_locked (gv, type);
        CU_ASSERT_EQ (type->scc->refc, 1);
        CU_ASSERT_EQ (type->scc->generated_minimal_ref->scc->refc, 1);
      }
    }
    else
      CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  }
  ddsi_type_unref_locked (gv, sibling);
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_TheoryDataPoints (ddsc_typewrap, scc_new_type_failure) = {
  CU_DataPoints (uint8_t, DDS_XTypes_EK_MINIMAL, DDS_XTypes_EK_COMPLETE),
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((uint8_t kind, bool fail_registration, bool keep_sibling), ddsc_typewrap, scc_new_type_failure,
    .init = typewrap_init, .fini = typewrap_fini)
{
  /* Reproduce failed construction after installing both an ordinary dependency
     and a map back to the new type. Finalizing the map must not recursively
     finalize the owner and release its earlier members a second time. */
  const uint32_t nslots = keep_sibling ? 2 : 1;
  ddsi_typeid_t ids[2];
  for (uint32_t n = 0; n < nslots; n++)
  {
    init_scc_typeid (&ids[n], (int32_t) nslots, (int32_t) n + 1);
    ids[n].x._u.sc_component_id.sc_component_id._d = kind;
    memset (ids[n].x._u.sc_component_id.sc_component_id._u.hash, 0, sizeof (DDS_XTypes_EquivalenceHash));
  }
  struct DDS_XTypes_TypeIdentifier int32_id = { ._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_TypeIdentifier map_id = {
    ._d = DDS_XTypes_TI_PLAIN_MAP_SMALL,
    ._u.map_sdefn = {
      .header = { .equiv_kind = kind, .element_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_EXTERNAL },
      .bound = 1,
      .element_identifier = &ids[0].x,
      .key_flags = DDS_XTypes_TRY_CONSTRUCT1,
      .key_identifier = &int32_id
    }
  };
  struct DDS_XTypes_TypeObject objects[2] = { 0 };
  struct DDS_XTypes_CompleteStructMember complete_members[2][4] = { 0 };
  struct DDS_XTypes_MinimalStructMember minimal_members[2][4] = { 0 };
  for (uint32_t n = 0; n < nslots; n++)
  {
    const uint32_t nmembers = n == 0 ? 4 : 1;
    for (uint32_t m = 0; m < nmembers; m++)
    {
      struct DDS_XTypes_CommonStructMember common = {
        .member_id = m,
        .member_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_EXTERNAL,
        .member_type_id = { ._d = DDS_XTypes_TK_INT64 }
      };
      if (n == 1 || m == 1)
        common.member_type_id = map_id;
      else if (m == 2 && keep_sibling)
        common.member_type_id = ids[1].x;
      else if (m == 3)
      {
        if (fail_registration)
          common.member_type_id._d = DDS_XTypes_TK_NONE;
        else
          common.member_id = 0; /* Reject only after all dependencies are installed. */
      }
      complete_members[n][m].common = common;
      snprintf (complete_members[n][m].detail.name, sizeof (complete_members[n][m].detail.name), "m%u", m);
      minimal_members[n][m].common = common;
      ddsi_xt_get_namehash (minimal_members[n][m].detail.name_hash, complete_members[n][m].detail.name);
    }
    objects[n]._d = kind;
    if (kind == DDS_XTypes_EK_COMPLETE)
    {
      objects[n]._u.complete._d = DDS_XTypes_TK_STRUCTURE;
      objects[n]._u.complete._u.struct_type.struct_flags = DDS_XTypes_IS_FINAL;
      objects[n]._u.complete._u.struct_type.member_seq._length = nmembers;
      objects[n]._u.complete._u.struct_type.member_seq._buffer = complete_members[n];
    }
    else
    {
      objects[n]._u.minimal._d = DDS_XTypes_TK_STRUCTURE;
      objects[n]._u.minimal._u.struct_type.struct_flags = DDS_XTypes_IS_FINAL;
      objects[n]._u.minimal._u.struct_type.member_seq._length = nmembers;
      objects[n]._u.minimal._u.struct_type.member_seq._buffer = minimal_members[n];
    }
  }
  DDS_XTypes_EquivalenceHash hash;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_scc_hash (hash, objects, nslots), DDS_RETCODE_OK);
  DDS_XTypes_TypeIdentifierTypeObjectPair pairs[2];
  for (uint32_t n = 0; n < nslots; n++)
  {
    memcpy (ids[n].x._u.sc_component_id.sc_component_id._u.hash, hash, sizeof (hash));
    pairs[n] = (DDS_XTypes_TypeIdentifierTypeObjectPair) { .type_identifier = ids[n].x, .type_object = objects[n] };
  }
  if (keep_sibling)
  {
    complete_members[0][2].common.member_type_id = ids[1].x;
    minimal_members[0][2].common.member_type_id = ids[1].x;
  }
  dds_sequence_DDS_XTypes_TypeIdentifierTypeObjectPair pairseq = { ._length = nslots, ._buffer = pairs };
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *sibling = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  if (keep_sibling)
    CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &sibling, &ids[1]), DDS_RETCODE_OK);
  CU_ASSERT_FATAL (sibling == NULL || sibling->scc != NULL);
  struct ddsi_type_scc *scc = sibling ? sibling->scc : NULL;
  for (uint32_t attempt = 0; attempt < 2; attempt++)
  {
    bool complete = false;
    CU_ASSERT_EQ (ddsi_type_add_scc_typeobjs_locked (gv, &pairseq, &ids[0].x, true, &complete), DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT (complete);
    CU_ASSERT_EQ (ddsi_type_lookup_locked (gv, &ids[0]), NULL);
    CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps));
    CU_ASSERT (ddsrt_avl_is_empty (&gv->typedeps_reverse));
    if (sibling != NULL)
    {
      CU_ASSERT_EQ (ddsi_type_lookup_locked (gv, &ids[1]), sibling);
      CU_ASSERT_EQ (sibling->refc, 1);
      CU_ASSERT_EQ (sibling->state, DDSI_TYPE_INVALID);
      CU_ASSERT_EQ (sibling->scc, scc);
      CU_ASSERT_NEQ_FATAL (scc, NULL);
      CU_ASSERT (!scc->active);
      CU_ASSERT_EQ (scc->n_types, nslots);
      CU_ASSERT_EQ (scc->types[0], NULL);
      CU_ASSERT_EQ (scc->types[1], sibling);
    }
    else
      CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  }
  ddsi_type_unref_locked (gv, sibling);
  CU_ASSERT (ddsrt_avl_is_empty (&gv->typelib));
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, small_map_key_flags_compare_orders)
{
  struct DDS_XTypes_TypeIdentifier key_typeid = { ._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_TypeIdentifier element_typeid = { ._d = DDS_XTypes_TK_INT64 };
  ddsi_typeid_t map_a = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_MAP_SMALL,
      ._u.map_sdefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_MINIMAL },
        .bound = 1,
        .element_identifier = &element_typeid,
        .key_flags = 1,
        .key_identifier = &key_typeid
      }
    }
  };
  ddsi_typeid_t map_b = map_a;
  map_b.x._u.map_sdefn.key_flags = 2;

  CU_ASSERT (ddsi_typeid_compare (&map_a, &map_b) < 0);
  CU_ASSERT (ddsi_typeid_compare (&map_b, &map_a) > 0);
}

CU_Test (ddsc_typewrap, typeid_compare_laws)
{
  struct DDS_XTypes_TypeIdentifier tid_i16 = { ._d = DDS_XTypes_TK_INT16 };
  struct DDS_XTypes_TypeIdentifier tid_i32 = { ._d = DDS_XTypes_TK_INT32 };
  struct DDS_XTypes_TypeIdentifier tid_i64 = { ._d = DDS_XTypes_TK_INT64 };

  ddsi_typeid_t prim_low = { .x = { ._d = DDS_XTypes_TK_BOOLEAN } };
  ddsi_typeid_t prim_mid = { .x = { ._d = DDS_XTypes_TK_INT32 } };
  ddsi_typeid_t prim_high = { .x = { ._d = DDS_XTypes_TK_INT64 } };

  ddsi_typeid_t str8s_low = { .x = { ._d = DDS_XTypes_TI_STRING8_SMALL, ._u.string_sdefn = { .bound = 1 } } };
  ddsi_typeid_t str8s_mid = str8s_low, str8s_high = str8s_low;
  str8s_mid.x._u.string_sdefn.bound = 2;
  str8s_high.x._u.string_sdefn.bound = 3;

  ddsi_typeid_t str8l_low = { .x = { ._d = DDS_XTypes_TI_STRING8_LARGE, ._u.string_ldefn = { .bound = 1 } } };
  ddsi_typeid_t str8l_mid = str8l_low, str8l_high = str8l_low;
  str8l_mid.x._u.string_ldefn.bound = 2;
  str8l_high.x._u.string_ldefn.bound = 3;

  ddsi_typeid_t str16s_low = { .x = { ._d = DDS_XTypes_TI_STRING16_SMALL, ._u.string_sdefn = { .bound = 1 } } };
  ddsi_typeid_t str16s_mid = str16s_low, str16s_high = str16s_low;
  str16s_mid.x._u.string_sdefn.bound = 2;
  str16s_high.x._u.string_sdefn.bound = 3;

  ddsi_typeid_t str16l_low = { .x = { ._d = DDS_XTypes_TI_STRING16_LARGE, ._u.string_ldefn = { .bound = 1 } } };
  ddsi_typeid_t str16l_mid = str16l_low, str16l_high = str16l_low;
  str16l_mid.x._u.string_ldefn.bound = 2;
  str16l_high.x._u.string_ldefn.bound = 3;

  ddsi_typeid_t hash_low = { .x = { ._d = DDS_XTypes_EK_MINIMAL } };
  ddsi_typeid_t hash_mid = hash_low, hash_high = hash_low;
  fill_equivalence_hash (hash_low.x._u.equivalence_hash, 0x10);
  fill_equivalence_hash (hash_mid.x._u.equivalence_hash, 0x20);
  fill_equivalence_hash (hash_high.x._u.equivalence_hash, 0x30);

  ddsi_typeid_t equiv_kind_low = hash_low;
  ddsi_typeid_t equiv_kind_mid = hash_low;
  ddsi_typeid_t equiv_kind_high = hash_mid;
  equiv_kind_mid.x._d = DDS_XTypes_EK_COMPLETE;
  equiv_kind_high.x._d = DDS_XTypes_EK_COMPLETE;

  ddsi_typeid_t scc_len_low, scc_len_mid, scc_len_high;
  init_scc_typeid (&scc_len_low, 1, 1);
  init_scc_typeid (&scc_len_mid, 2, 1);
  init_scc_typeid (&scc_len_high, 3, 1);

  ddsi_typeid_t scc_index_low, scc_index_mid, scc_index_high;
  init_scc_typeid (&scc_index_low, 3, 1);
  init_scc_typeid (&scc_index_mid, 3, 2);
  init_scc_typeid (&scc_index_high, 3, 3);

  ddsi_typeid_t scc_hash_low, scc_hash_mid, scc_hash_high;
  init_scc_typeid (&scc_hash_low, 3, 1);
  init_scc_typeid (&scc_hash_mid, 3, 1);
  init_scc_typeid (&scc_hash_high, 3, 1);
  fill_equivalence_hash (scc_hash_low.x._u.sc_component_id.sc_component_id._u.hash, 0x10);
  fill_equivalence_hash (scc_hash_mid.x._u.sc_component_id.sc_component_id._u.hash, 0x20);
  fill_equivalence_hash (scc_hash_high.x._u.sc_component_id.sc_component_id._u.hash, 0x30);

  ddsi_typeid_t scc_kind_low = scc_hash_low;
  ddsi_typeid_t scc_kind_mid = scc_hash_low;
  ddsi_typeid_t scc_kind_high = scc_hash_mid;
  scc_kind_low.x._u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_MINIMAL;
  scc_kind_mid.x._u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_COMPLETE;
  scc_kind_high.x._u.sc_component_id.sc_component_id._d = DDS_XTypes_EK_COMPLETE;

  ddsi_typeid_t seq_s_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_SEQUENCE_SMALL,
      ._u.seq_sdefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .bound = 1,
        .element_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t seq_s_header_kind_low = seq_s_base, seq_s_header_kind_mid = seq_s_base, seq_s_header_kind_high = seq_s_base;
  seq_s_header_kind_low.x._u.seq_sdefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  seq_s_header_kind_high.x._u.seq_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t seq_s_header_flags_low = seq_s_base, seq_s_header_flags_mid = seq_s_base, seq_s_header_flags_high = seq_s_base;
  seq_s_header_flags_mid.x._u.seq_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  seq_s_header_flags_high.x._u.seq_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t seq_s_element_low = seq_s_base, seq_s_element_mid = seq_s_base, seq_s_element_high = seq_s_base;
  seq_s_element_low.x._u.seq_sdefn.element_identifier = &tid_i16;
  seq_s_element_high.x._u.seq_sdefn.element_identifier = &tid_i64;
  ddsi_typeid_t seq_s_bound_low = seq_s_base, seq_s_bound_mid = seq_s_base, seq_s_bound_high = seq_s_base;
  seq_s_bound_mid.x._u.seq_sdefn.bound = 2;
  seq_s_bound_high.x._u.seq_sdefn.bound = 3;

  ddsi_typeid_t seq_l_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_SEQUENCE_LARGE,
      ._u.seq_ldefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .bound = 1,
        .element_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t seq_l_header_kind_low = seq_l_base, seq_l_header_kind_mid = seq_l_base, seq_l_header_kind_high = seq_l_base;
  seq_l_header_kind_low.x._u.seq_ldefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  seq_l_header_kind_high.x._u.seq_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t seq_l_header_flags_low = seq_l_base, seq_l_header_flags_mid = seq_l_base, seq_l_header_flags_high = seq_l_base;
  seq_l_header_flags_mid.x._u.seq_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  seq_l_header_flags_high.x._u.seq_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t seq_l_element_low = seq_l_base, seq_l_element_mid = seq_l_base, seq_l_element_high = seq_l_base;
  seq_l_element_low.x._u.seq_ldefn.element_identifier = &tid_i16;
  seq_l_element_high.x._u.seq_ldefn.element_identifier = &tid_i64;
  ddsi_typeid_t seq_l_bound_low = seq_l_base, seq_l_bound_mid = seq_l_base, seq_l_bound_high = seq_l_base;
  seq_l_bound_mid.x._u.seq_ldefn.bound = 2;
  seq_l_bound_high.x._u.seq_ldefn.bound = 3;

  DDS_XTypes_SBound sbounds_1[] = { 1 };
  DDS_XTypes_SBound sbounds_2[] = { 2 };
  DDS_XTypes_SBound sbounds_3[] = { 3 };
  DDS_XTypes_SBound sbounds_len2[] = { 1, 1 };
  DDS_XTypes_SBound sbounds_len3[] = { 1, 1, 1 };
  DDS_XTypes_LBound lbounds_1[] = { 1 };
  DDS_XTypes_LBound lbounds_2[] = { 2 };
  DDS_XTypes_LBound lbounds_3[] = { 3 };
  DDS_XTypes_LBound lbounds_len2[] = { 1, 1 };
  DDS_XTypes_LBound lbounds_len3[] = { 1, 1, 1 };

  ddsi_typeid_t array_s_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_ARRAY_SMALL,
      ._u.array_sdefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .array_bound_seq = { ._maximum = 1, ._length = 1, ._buffer = sbounds_1, ._release = false },
        .element_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t array_s_header_kind_low = array_s_base, array_s_header_kind_mid = array_s_base, array_s_header_kind_high = array_s_base;
  array_s_header_kind_low.x._u.array_sdefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  array_s_header_kind_high.x._u.array_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t array_s_header_flags_low = array_s_base, array_s_header_flags_mid = array_s_base, array_s_header_flags_high = array_s_base;
  array_s_header_flags_mid.x._u.array_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  array_s_header_flags_high.x._u.array_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t array_s_len_low = array_s_base, array_s_len_mid = array_s_base, array_s_len_high = array_s_base;
  array_s_len_mid.x._u.array_sdefn.array_bound_seq = (DDS_XTypes_SBoundSeq) { ._maximum = 2, ._length = 2, ._buffer = sbounds_len2, ._release = false };
  array_s_len_high.x._u.array_sdefn.array_bound_seq = (DDS_XTypes_SBoundSeq) { ._maximum = 3, ._length = 3, ._buffer = sbounds_len3, ._release = false };
  ddsi_typeid_t array_s_bound_low = array_s_base, array_s_bound_mid = array_s_base, array_s_bound_high = array_s_base;
  array_s_bound_mid.x._u.array_sdefn.array_bound_seq._buffer = sbounds_2;
  array_s_bound_high.x._u.array_sdefn.array_bound_seq._buffer = sbounds_3;
  ddsi_typeid_t array_s_element_low = array_s_base, array_s_element_mid = array_s_base, array_s_element_high = array_s_base;
  array_s_element_low.x._u.array_sdefn.element_identifier = &tid_i16;
  array_s_element_high.x._u.array_sdefn.element_identifier = &tid_i64;

  ddsi_typeid_t array_l_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_ARRAY_LARGE,
      ._u.array_ldefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .array_bound_seq = { ._maximum = 1, ._length = 1, ._buffer = lbounds_1, ._release = false },
        .element_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t array_l_header_kind_low = array_l_base, array_l_header_kind_mid = array_l_base, array_l_header_kind_high = array_l_base;
  array_l_header_kind_low.x._u.array_ldefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  array_l_header_kind_high.x._u.array_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t array_l_header_flags_low = array_l_base, array_l_header_flags_mid = array_l_base, array_l_header_flags_high = array_l_base;
  array_l_header_flags_mid.x._u.array_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  array_l_header_flags_high.x._u.array_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t array_l_len_low = array_l_base, array_l_len_mid = array_l_base, array_l_len_high = array_l_base;
  array_l_len_mid.x._u.array_ldefn.array_bound_seq = (DDS_XTypes_LBoundSeq) { ._maximum = 2, ._length = 2, ._buffer = lbounds_len2, ._release = false };
  array_l_len_high.x._u.array_ldefn.array_bound_seq = (DDS_XTypes_LBoundSeq) { ._maximum = 3, ._length = 3, ._buffer = lbounds_len3, ._release = false };
  ddsi_typeid_t array_l_bound_low = array_l_base, array_l_bound_mid = array_l_base, array_l_bound_high = array_l_base;
  array_l_bound_mid.x._u.array_ldefn.array_bound_seq._buffer = lbounds_2;
  array_l_bound_high.x._u.array_ldefn.array_bound_seq._buffer = lbounds_3;
  ddsi_typeid_t array_l_element_low = array_l_base, array_l_element_mid = array_l_base, array_l_element_high = array_l_base;
  array_l_element_low.x._u.array_ldefn.element_identifier = &tid_i16;
  array_l_element_high.x._u.array_ldefn.element_identifier = &tid_i64;

  ddsi_typeid_t map_s_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_MAP_SMALL,
      ._u.map_sdefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .bound = 1,
        .element_identifier = &tid_i32,
        .key_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD,
        .key_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t map_s_header_low = map_s_base, map_s_header_mid = map_s_base, map_s_header_high = map_s_base;
  map_s_header_low.x._u.map_sdefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  map_s_header_high.x._u.map_sdefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t map_s_bound_low = map_s_base, map_s_bound_mid = map_s_base, map_s_bound_high = map_s_base;
  map_s_bound_mid.x._u.map_sdefn.bound = 2;
  map_s_bound_high.x._u.map_sdefn.bound = 3;
  ddsi_typeid_t map_s_element_low = map_s_base, map_s_element_mid = map_s_base, map_s_element_high = map_s_base;
  map_s_element_low.x._u.map_sdefn.element_identifier = &tid_i16;
  map_s_element_high.x._u.map_sdefn.element_identifier = &tid_i64;
  ddsi_typeid_t map_s_key_flags_low = map_s_base, map_s_key_flags_mid = map_s_base, map_s_key_flags_high = map_s_base;
  map_s_key_flags_mid.x._u.map_sdefn.key_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  map_s_key_flags_high.x._u.map_sdefn.key_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t map_s_key_low = map_s_base, map_s_key_mid = map_s_base, map_s_key_high = map_s_base;
  map_s_key_low.x._u.map_sdefn.key_identifier = &tid_i16;
  map_s_key_high.x._u.map_sdefn.key_identifier = &tid_i64;

  ddsi_typeid_t map_l_base = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_MAP_LARGE,
      ._u.map_ldefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE, .element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD },
        .bound = 1,
        .element_identifier = &tid_i32,
        .key_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD,
        .key_identifier = &tid_i32
      }
    }
  };
  ddsi_typeid_t map_l_header_low = map_l_base, map_l_header_mid = map_l_base, map_l_header_high = map_l_base;
  map_l_header_low.x._u.map_ldefn.header.equiv_kind = DDS_XTypes_EK_MINIMAL;
  map_l_header_high.x._u.map_ldefn.header.element_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  ddsi_typeid_t map_l_bound_low = map_l_base, map_l_bound_mid = map_l_base, map_l_bound_high = map_l_base;
  map_l_bound_mid.x._u.map_ldefn.bound = 2;
  map_l_bound_high.x._u.map_ldefn.bound = 3;
  ddsi_typeid_t map_l_element_low = map_l_base, map_l_element_mid = map_l_base, map_l_element_high = map_l_base;
  map_l_element_low.x._u.map_ldefn.element_identifier = &tid_i16;
  map_l_element_high.x._u.map_ldefn.element_identifier = &tid_i64;
  ddsi_typeid_t map_l_key_flags_low = map_l_base, map_l_key_flags_mid = map_l_base, map_l_key_flags_high = map_l_base;
  map_l_key_flags_mid.x._u.map_ldefn.key_flags = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
  map_l_key_flags_high.x._u.map_ldefn.key_flags = DDS_XTypes_TRY_CONSTRUCT_TRIM;
  ddsi_typeid_t map_l_key_low = map_l_base, map_l_key_mid = map_l_base, map_l_key_high = map_l_base;
  map_l_key_low.x._u.map_ldefn.key_identifier = &tid_i16;
  map_l_key_high.x._u.map_ldefn.key_identifier = &tid_i64;

  const struct typeid_compare_case cases[] = {
    { "null identifier", NULL, &prim_low, &prim_mid },
    { "primitive kind", &prim_low, &prim_mid, &prim_high },
    { "string8 small bound", &str8s_low, &str8s_mid, &str8s_high },
    { "string8 large bound", &str8l_low, &str8l_mid, &str8l_high },
    { "string16 small bound", &str16s_low, &str16s_mid, &str16s_high },
    { "string16 large bound", &str16l_low, &str16l_mid, &str16l_high },
    { "equivalence kind", &equiv_kind_low, &equiv_kind_mid, &equiv_kind_high },
    { "equivalence hash", &hash_low, &hash_mid, &hash_high },
    { "scc kind", &scc_kind_low, &scc_kind_mid, &scc_kind_high },
    { "scc length", &scc_len_low, &scc_len_mid, &scc_len_high },
    { "scc index", &scc_index_low, &scc_index_mid, &scc_index_high },
    { "scc hash", &scc_hash_low, &scc_hash_mid, &scc_hash_high },
    { "sequence small header kind", &seq_s_header_kind_low, &seq_s_header_kind_mid, &seq_s_header_kind_high },
    { "sequence small header flags", &seq_s_header_flags_low, &seq_s_header_flags_mid, &seq_s_header_flags_high },
    { "sequence small element", &seq_s_element_low, &seq_s_element_mid, &seq_s_element_high },
    { "sequence small bound", &seq_s_bound_low, &seq_s_bound_mid, &seq_s_bound_high },
    { "sequence large header kind", &seq_l_header_kind_low, &seq_l_header_kind_mid, &seq_l_header_kind_high },
    { "sequence large header flags", &seq_l_header_flags_low, &seq_l_header_flags_mid, &seq_l_header_flags_high },
    { "sequence large element", &seq_l_element_low, &seq_l_element_mid, &seq_l_element_high },
    { "sequence large bound", &seq_l_bound_low, &seq_l_bound_mid, &seq_l_bound_high },
    { "array small header kind", &array_s_header_kind_low, &array_s_header_kind_mid, &array_s_header_kind_high },
    { "array small header flags", &array_s_header_flags_low, &array_s_header_flags_mid, &array_s_header_flags_high },
    { "array small length", &array_s_len_low, &array_s_len_mid, &array_s_len_high },
    { "array small bound", &array_s_bound_low, &array_s_bound_mid, &array_s_bound_high },
    { "array small element", &array_s_element_low, &array_s_element_mid, &array_s_element_high },
    { "array large header kind", &array_l_header_kind_low, &array_l_header_kind_mid, &array_l_header_kind_high },
    { "array large header flags", &array_l_header_flags_low, &array_l_header_flags_mid, &array_l_header_flags_high },
    { "array large length", &array_l_len_low, &array_l_len_mid, &array_l_len_high },
    { "array large bound", &array_l_bound_low, &array_l_bound_mid, &array_l_bound_high },
    { "array large element", &array_l_element_low, &array_l_element_mid, &array_l_element_high },
    { "map small header", &map_s_header_low, &map_s_header_mid, &map_s_header_high },
    { "map small bound", &map_s_bound_low, &map_s_bound_mid, &map_s_bound_high },
    { "map small element", &map_s_element_low, &map_s_element_mid, &map_s_element_high },
    { "map small key flags", &map_s_key_flags_low, &map_s_key_flags_mid, &map_s_key_flags_high },
    { "map small key", &map_s_key_low, &map_s_key_mid, &map_s_key_high },
    { "map large header", &map_l_header_low, &map_l_header_mid, &map_l_header_high },
    { "map large bound", &map_l_bound_low, &map_l_bound_mid, &map_l_bound_high },
    { "map large element", &map_l_element_low, &map_l_element_mid, &map_l_element_high },
    { "map large key flags", &map_l_key_flags_low, &map_l_key_flags_mid, &map_l_key_flags_high },
    { "map large key", &map_l_key_low, &map_l_key_mid, &map_l_key_high }
  };

  for (size_t n = 0; n < sizeof (cases) / sizeof (cases[0]); n++)
    assert_typeid_compare_laws (&cases[n]);
}

CU_Test (ddsc_typewrap, typeid_compare_impl_orders_null)
{
  struct DDS_XTypes_TypeIdentifier tid = { ._d = DDS_XTypes_TK_INT32 };

  assert_cmp_sign ("null/null", ddsi_typeid_compare_impl (NULL, NULL), 0);
  assert_cmp_sign ("null/non-null", ddsi_typeid_compare_impl (NULL, &tid), -1);
  assert_cmp_sign ("non-null/null", ddsi_typeid_compare_impl (&tid, NULL), 1);
}

CU_Test (ddsc_typewrap, large_map_kind_uses_key_identifier)
{
  struct DDS_XTypes_TypeIdentifier key_typeid = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.equivalence_hash = { 1 }
  };
  struct DDS_XTypes_TypeIdentifier element_typeid = { ._d = DDS_XTypes_TK_INT32 };
  ddsi_typeid_t map_typeid = {
    .x = {
      ._d = DDS_XTypes_TI_PLAIN_MAP_LARGE,
      ._u.map_ldefn = {
        .header = { .equiv_kind = DDS_XTypes_EK_COMPLETE },
        .bound = 1000,
        .element_identifier = &element_typeid,
        .key_identifier = &key_typeid
      }
    }
  };
  CU_ASSERT_EQ (ddsi_typeid_kind (&map_typeid), DDSI_TYPEID_KIND_PLAIN_COLLECTION_COMPLETE);
}

static void check_enum_typeobject (
    const char *name,
    uint16_t bit_bound,
    const struct enum_literal *literals,
    uint32_t n_literals,
    dds_return_t expected_ret)
{
  struct DDS_XTypes_CompleteEnumeratedLiteral literal_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_literals, sizeof (literal_buf) / sizeof (literal_buf[0]));
  for (uint32_t n = 0; n < n_literals; n++)
  {
    literal_buf[n].common.value = literals[n].value;
    ddsrt_strlcpy (literal_buf[n].detail.name, literals[n].name, sizeof (literal_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_ENUM,
      ._u.enumerated_type = {
        .enum_flags = DDS_XTypes_IS_FINAL,
        .header = { .common = { .bit_bound = bit_bound } },
        .literal_seq = {
          ._maximum = n_literals,
          ._length = n_literals,
          ._buffer = literal_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.enumerated_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.enumerated_type.header.detail.type_name));

  check_typeobject (&typeobj, expected_ret);
}

static void check_bitmask_typeobject (
    const char *name,
    uint16_t bit_bound,
    const struct bitflag *bitflags,
    uint32_t n_bitflags,
    dds_return_t expected_ret)
{
  struct DDS_XTypes_CompleteBitflag bitflag_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_bitflags, sizeof (bitflag_buf) / sizeof (bitflag_buf[0]));
  for (uint32_t n = 0; n < n_bitflags; n++)
  {
    bitflag_buf[n].common.position = bitflags[n].position;
    ddsrt_strlcpy (bitflag_buf[n].detail.name, bitflags[n].name, sizeof (bitflag_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_BITMASK,
      ._u.bitmask_type = {
        .bitmask_flags = DDS_XTypes_IS_FINAL,
        .header = { .common = { .bit_bound = bit_bound } },
        .flag_seq = {
          ._maximum = n_bitflags,
          ._length = n_bitflags,
          ._buffer = bitflag_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.bitmask_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.bitmask_type.header.detail.type_name));

  check_typeobject (&typeobj, expected_ret);
}

static void check_struct_typeobject (
    const char *name,
    const struct struct_member *members,
    uint32_t n_members,
    dds_return_t expected_ret)
{
  struct DDS_XTypes_CompleteStructMember member_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_members, sizeof (member_buf) / sizeof (member_buf[0]));
  for (uint32_t n = 0; n < n_members; n++)
  {
    member_buf[n].common.member_id = members[n].id;
    member_buf[n].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
    member_buf[n].common.member_type_id._d = DDS_XTypes_TK_INT32;
    ddsrt_strlcpy (member_buf[n].detail.name, members[n].name, sizeof (member_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_STRUCTURE,
      ._u.struct_type = {
        .struct_flags = DDS_XTypes_IS_FINAL,
        .member_seq = {
          ._maximum = n_members,
          ._length = n_members,
          ._buffer = member_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.struct_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.struct_type.header.detail.type_name));

  check_typeobject (&typeobj, expected_ret);
}

static void check_union_typeobject (
    const char *name,
    uint8_t discriminator_type,
    const struct union_member *members,
    uint32_t n_members,
    uint16_t union_flags,
    dds_return_t expected_ret)
{
  int32_t label_buf[5] = {0};
  struct DDS_XTypes_CompleteUnionMember member_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_members, sizeof (member_buf) / sizeof (member_buf[0]));
  for (uint32_t n = 0; n < n_members; n++)
  {
    label_buf[n] = members[n].label;
    member_buf[n].common.member_id = members[n].id;
    member_buf[n].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
    member_buf[n].common.type_id._d = DDS_XTypes_TK_INT32;
    member_buf[n].common.label_seq._maximum = 1;
    member_buf[n].common.label_seq._length = 1;
    member_buf[n].common.label_seq._buffer = &label_buf[n];
    member_buf[n].common.label_seq._release = false;
    ddsrt_strlcpy (member_buf[n].detail.name, members[n].name, sizeof (member_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_UNION,
      ._u.union_type = {
        .union_flags = union_flags,
        .discriminator = {
          .common = {
            .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
            .type_id = { ._d = discriminator_type }
          }
        },
        .member_seq = {
          ._maximum = n_members,
          ._length = n_members,
          ._buffer = member_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.union_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.union_type.header.detail.type_name));

  check_typeobject (&typeobj, expected_ret);
}

static void check_final_union_typeobject (
    const char *name,
    uint8_t discriminator_type,
    const struct union_member *members,
    uint32_t n_members,
    dds_return_t expected_ret)
{
  check_union_typeobject (name, discriminator_type, members, n_members,
      DDS_XTypes_IS_FINAL, expected_ret);
}

static void check_union_discriminator_typeobject (
    const char *name,
    const struct DDS_XTypes_TypeIdentifier *discriminator_type,
    const struct union_member *members,
    uint32_t n_members,
    dds_return_t expected_ret)
{
  int32_t label_buf[5] = {0};
  struct DDS_XTypes_CompleteUnionMember member_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_members, sizeof (member_buf) / sizeof (member_buf[0]));
  for (uint32_t n = 0; n < n_members; n++)
  {
    label_buf[n] = members[n].label;
    member_buf[n].common.member_id = members[n].id;
    member_buf[n].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
    member_buf[n].common.type_id._d = DDS_XTypes_TK_INT32;
    member_buf[n].common.label_seq._maximum = 1;
    member_buf[n].common.label_seq._length = 1;
    member_buf[n].common.label_seq._buffer = &label_buf[n];
    member_buf[n].common.label_seq._release = false;
    ddsrt_strlcpy (member_buf[n].detail.name, members[n].name, sizeof (member_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_UNION,
      ._u.union_type = {
        .union_flags = DDS_XTypes_IS_FINAL,
        .discriminator = {
          .common = {
            .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
            .type_id = *discriminator_type
          }
        },
        .member_seq = {
          ._maximum = n_members,
          ._length = n_members,
          ._buffer = member_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.union_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.union_type.header.detail.type_name));

  check_typeobject (&typeobj, expected_ret);
}

static void check_union_enum_typeobject (
    const char *name,
    const char *enum_name,
    uint16_t bit_bound,
    const struct enum_literal *literals,
    uint32_t n_literals,
    const struct union_member *members,
    uint32_t n_members,
    dds_return_t expected_ret)
{
  struct DDS_XTypes_CompleteEnumeratedLiteral literal_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_literals, sizeof (literal_buf) / sizeof (literal_buf[0]));
  for (uint32_t n = 0; n < n_literals; n++)
  {
    literal_buf[n].common.value = literals[n].value;
    ddsrt_strlcpy (literal_buf[n].detail.name, literals[n].name, sizeof (literal_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject enum_typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_ENUM,
      ._u.enumerated_type = {
        .enum_flags = DDS_XTypes_IS_FINAL,
        .header = { .common = { .bit_bound = bit_bound } },
        .literal_seq = {
          ._maximum = n_literals,
          ._length = n_literals,
          ._buffer = literal_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (enum_typeobj._u.complete._u.enumerated_type.header.detail.type_name, enum_name,
      sizeof (enum_typeobj._u.complete._u.enumerated_type.header.detail.type_name));

  ddsi_typeid_t enum_typeid;
  dds_return_t ret = ddsi_typeobj_get_hash_id (&enum_typeobj, &enum_typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  int32_t label_buf[5] = {0};
  struct DDS_XTypes_CompleteUnionMember member_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_members, sizeof (member_buf) / sizeof (member_buf[0]));
  for (uint32_t n = 0; n < n_members; n++)
  {
    label_buf[n] = members[n].label;
    member_buf[n].common.member_id = members[n].id;
    member_buf[n].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
    member_buf[n].common.type_id._d = DDS_XTypes_TK_INT32;
    member_buf[n].common.label_seq._maximum = 1;
    member_buf[n].common.label_seq._length = 1;
    member_buf[n].common.label_seq._buffer = &label_buf[n];
    member_buf[n].common.label_seq._release = false;
    ddsrt_strlcpy (member_buf[n].detail.name, members[n].name, sizeof (member_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_UNION,
      ._u.union_type = {
        .union_flags = DDS_XTypes_IS_FINAL,
        .discriminator = {
          .common = {
            .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
            .type_id = enum_typeid.x
          }
        },
        .member_seq = {
          ._maximum = n_members,
          ._length = n_members,
          ._buffer = member_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.union_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.union_type.header.detail.type_name));

  ddsi_typeid_t typeid;
  ret = ddsi_typeobj_get_hash_id (&typeobj, &typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *enum_type = NULL, *type = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  ret = ddsi_type_ref_id_locked (gv, &enum_type, &enum_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    ret = ddsi_type_add_typeobj (gv, enum_type, &enum_typeobj);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  }

  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    ret = ddsi_type_add_typeobj (gv, type, &typeobj);
    CU_ASSERT_EQ (ret, expected_ret);
  }
  ddsi_type_unref_locked (gv, type);
  ddsi_type_unref_locked (gv, enum_type);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

static void check_union_bitmask_typeobject (
    const char *name,
    const char *bitmask_name,
    uint16_t bit_bound,
    const struct bitflag *bitflags,
    uint32_t n_bitflags,
    const struct union_member *members,
    uint32_t n_members,
    dds_return_t expected_ret)
{
  struct DDS_XTypes_CompleteBitflag bitflag_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_bitflags, sizeof (bitflag_buf) / sizeof (bitflag_buf[0]));
  for (uint32_t n = 0; n < n_bitflags; n++)
  {
    bitflag_buf[n].common.position = bitflags[n].position;
    ddsrt_strlcpy (bitflag_buf[n].detail.name, bitflags[n].name, sizeof (bitflag_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject bitmask_typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_BITMASK,
      ._u.bitmask_type = {
        .bitmask_flags = DDS_XTypes_IS_FINAL,
        .header = { .common = { .bit_bound = bit_bound } },
        .flag_seq = {
          ._maximum = n_bitflags,
          ._length = n_bitflags,
          ._buffer = bitflag_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (bitmask_typeobj._u.complete._u.bitmask_type.header.detail.type_name, bitmask_name,
      sizeof (bitmask_typeobj._u.complete._u.bitmask_type.header.detail.type_name));

  ddsi_typeid_t bitmask_typeid;
  dds_return_t ret = ddsi_typeobj_get_hash_id (&bitmask_typeobj, &bitmask_typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  int32_t label_buf[5] = {0};
  struct DDS_XTypes_CompleteUnionMember member_buf[5] = {0};
  CU_ASSERT_LEQ_FATAL (n_members, sizeof (member_buf) / sizeof (member_buf[0]));
  for (uint32_t n = 0; n < n_members; n++)
  {
    label_buf[n] = members[n].label;
    member_buf[n].common.member_id = members[n].id;
    member_buf[n].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1;
    member_buf[n].common.type_id._d = DDS_XTypes_TK_INT32;
    member_buf[n].common.label_seq._maximum = 1;
    member_buf[n].common.label_seq._length = 1;
    member_buf[n].common.label_seq._buffer = &label_buf[n];
    member_buf[n].common.label_seq._release = false;
    ddsrt_strlcpy (member_buf[n].detail.name, members[n].name, sizeof (member_buf[n].detail.name));
  }

  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_UNION,
      ._u.union_type = {
        .union_flags = DDS_XTypes_IS_FINAL,
        .discriminator = {
          .common = {
            .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
            .type_id = bitmask_typeid.x
          }
        },
        .member_seq = {
          ._maximum = n_members,
          ._length = n_members,
          ._buffer = member_buf,
          ._release = false
        }
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.union_type.header.detail.type_name, name,
      sizeof (typeobj._u.complete._u.union_type.header.detail.type_name));

  ddsi_typeid_t typeid;
  ret = ddsi_typeobj_get_hash_id (&typeobj, &typeid);
  CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *bitmask_type = NULL, *type = NULL;
  ddsrt_mutex_lock (&gv->typelib_lock);
  ret = ddsi_type_ref_id_locked (gv, &bitmask_type, &bitmask_typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    ret = ddsi_type_add_typeobj (gv, bitmask_type, &bitmask_typeobj);
    CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  }

  ret = ddsi_type_ref_id_locked (gv, &type, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK)
  {
    ret = ddsi_type_add_typeobj (gv, type, &typeobj);
    CU_ASSERT_EQ (ret, expected_ret);
  }
  ddsi_type_unref_locked (gv, type);
  ddsi_type_unref_locked (gv, bitmask_type);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, invalid_enum_typeobject, .init = typewrap_init, .fini = typewrap_fini)
{
  const struct enum_literal duplicate_adjacent[] = {
    { "DuplicateAdjacentA", 1 },
    { "DuplicateAdjacentB", 1 },
    { "DuplicateAdjacentC", 2 }
  };
  check_enum_typeobject ("DuplicateAdjacent", 4, duplicate_adjacent,
      sizeof (duplicate_adjacent) / sizeof (duplicate_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_unsorted[] = {
    { "DuplicateUnsortedA", 0 },
    { "DuplicateUnsortedB", 3 },
    { "DuplicateUnsortedC", 12 },
    { "DuplicateUnsortedD", 3 }
  };
  check_enum_typeobject ("DuplicateUnsorted", 5, duplicate_unsorted,
      sizeof (duplicate_unsorted) / sizeof (duplicate_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_at_min[] = {
    { "DuplicateAtMinA", 7 },
    { "DuplicateAtMinB", 0 },
    { "DuplicateAtMinC", 5 },
    { "DuplicateAtMinD", 0 }
  };
  check_enum_typeobject ("DuplicateAtMinAfterSort", 4, duplicate_at_min,
      sizeof (duplicate_at_min) / sizeof (duplicate_at_min[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_at_max[] = {
    { "DuplicateAtMaxA", 0 },
    { "DuplicateAtMaxB", 7 },
    { "DuplicateAtMaxC", 1 },
    { "DuplicateAtMaxD", 7 }
  };
  check_enum_typeobject ("DuplicateAtMaxAfterSort", 4, duplicate_at_max,
      sizeof (duplicate_at_max) / sizeof (duplicate_at_max[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_run[] = {
    { "DuplicateRunA", 6 },
    { "DuplicateRunB", 2 },
    { "DuplicateRunC", 2 },
    { "DuplicateRunD", 1 },
    { "DuplicateRunE", 2 }
  };
  check_enum_typeobject ("DuplicateRunAfterSort", 4, duplicate_run,
      sizeof (duplicate_run) / sizeof (duplicate_run[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_name_adjacent[] = {
    { "DuplicateNameAdjacentA", 0 },
    { "DuplicateNameAdjacentA", 1 },
    { "DuplicateNameAdjacentC", 2 }
  };
  check_enum_typeobject ("DuplicateNameAdjacent", 4, duplicate_name_adjacent,
      sizeof (duplicate_name_adjacent) / sizeof (duplicate_name_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_name_unsorted[] = {
    { "DuplicateNameUnsortedA", 3 },
    { "DuplicateNameUnsortedB", 1 },
    { "DuplicateNameUnsortedA", 2 },
    { "DuplicateNameUnsortedD", 4 }
  };
  check_enum_typeobject ("DuplicateNameUnsorted", 4, duplicate_name_unsorted,
      sizeof (duplicate_name_unsorted) / sizeof (duplicate_name_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal duplicate_name_run[] = {
    { "DuplicateNameRunA", 5 },
    { "DuplicateNameRunB", 3 },
    { "DuplicateNameRunB", 0 },
    { "DuplicateNameRunD", 2 },
    { "DuplicateNameRunB", 4 }
  };
  check_enum_typeobject ("DuplicateNameRun", 4, duplicate_name_run,
      sizeof (duplicate_name_run) / sizeof (duplicate_name_run[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal too_large_two_bits[] = {
    { "TwoBitsMin", -2 },
    { "TwoBitsMax", 1 },
    { "TwoBitsTooLarge", 2 }
  };
  check_enum_typeobject ("TooLargeForTwoBits", 2, too_large_two_bits,
      sizeof (too_large_two_bits) / sizeof (too_large_two_bits[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal too_large_eight_bits[] = {
    { "EightBitsMin", -128 },
    { "EightBitsMax", 127 },
    { "EightBitsTooLarge", 128 }
  };
  check_enum_typeobject ("TooLargeForEightBits", 8, too_large_eight_bits,
      sizeof (too_large_eight_bits) / sizeof (too_large_eight_bits[0]), DDS_RETCODE_BAD_PARAMETER);

  check_enum_typeobject ("NoSymbols", 8, NULL, 0, DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal negative_values[] = {
    { "NegativeMin", -1 },
    { "NegativeMid", 0 }
  };
  check_enum_typeobject ("NegativeValues", 1, negative_values,
      sizeof (negative_values) / sizeof (negative_values[0]), DDS_RETCODE_OK);
}

CU_Test (ddsc_typewrap, invalid_bitmask_typeobject, .init = typewrap_init, .fini = typewrap_fini)
{
  const struct bitflag duplicate_adjacent[] = {
    { "DuplicateAdjacentA", 1 },
    { "DuplicateAdjacentB", 1 },
    { "DuplicateAdjacentC", 2 }
  };
  check_bitmask_typeobject ("DuplicateAdjacentBitflag", 8, duplicate_adjacent,
      sizeof (duplicate_adjacent) / sizeof (duplicate_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag duplicate_unsorted[] = {
    { "DuplicateUnsortedA", 7 },
    { "DuplicateUnsortedB", 2 },
    { "DuplicateUnsortedC", 5 },
    { "DuplicateUnsortedD", 2 }
  };
  check_bitmask_typeobject ("DuplicateUnsortedBitflag", 8, duplicate_unsorted,
      sizeof (duplicate_unsorted) / sizeof (duplicate_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag duplicate_run[] = {
    { "DuplicateRunA", 6 },
    { "DuplicateRunB", 2 },
    { "DuplicateRunC", 2 },
    { "DuplicateRunD", 5 },
    { "DuplicateRunE", 2 }
  };
  check_bitmask_typeobject ("DuplicateRunBitflag", 8, duplicate_run,
      sizeof (duplicate_run) / sizeof (duplicate_run[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag duplicate_name_adjacent[] = {
    { "DuplicateNameAdjacentA", 0 },
    { "DuplicateNameAdjacentA", 1 },
    { "DuplicateNameAdjacentC", 2 }
  };
  check_bitmask_typeobject ("DuplicateNameAdjacentBitflag", 8, duplicate_name_adjacent,
      sizeof (duplicate_name_adjacent) / sizeof (duplicate_name_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag duplicate_name_unsorted[] = {
    { "DuplicateNameUnsortedA", 0 },
    { "DuplicateNameUnsortedB", 2 },
    { "DuplicateNameUnsortedA", 4 },
    { "DuplicateNameUnsortedD", 6 }
  };
  check_bitmask_typeobject ("DuplicateNameUnsortedBitflag", 8, duplicate_name_unsorted,
      sizeof (duplicate_name_unsorted) / sizeof (duplicate_name_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag too_large_eight_bits[] = {
    { "EightBitsFirst", 0 },
    { "EightBitsLast", 7 },
    { "EightBitsTooLarge", 8 }
  };
  check_bitmask_typeobject ("TooLargeForEightBitBitmask", 8, too_large_eight_bits,
      sizeof (too_large_eight_bits) / sizeof (too_large_eight_bits[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag too_large_sixty_four_bits[] = {
    { "SixtyFourBitsFirst", 0 },
    { "SixtyFourBitsLast", 63 },
    { "SixtyFourBitsTooLarge", 64 }
  };
  check_bitmask_typeobject ("TooLargeForSixtyFourBitBitmask", 64, too_large_sixty_four_bits,
      sizeof (too_large_sixty_four_bits) / sizeof (too_large_sixty_four_bits[0]), DDS_RETCODE_BAD_PARAMETER);

  check_bitmask_typeobject ("NoBitflags", 8, NULL, 0, DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag valid_positions[] = {
    { "ValidFirst", 0 },
    { "ValidMiddle", 31 },
    { "ValidLast", 63 }
  };
  check_bitmask_typeobject ("ValidSixtyFourBitBitmask", 64, valid_positions,
      sizeof (valid_positions) / sizeof (valid_positions[0]), DDS_RETCODE_OK);
}

CU_Test (ddsc_typewrap, invalid_bitset_typeobject_hash)
{
  struct DDS_XTypes_TypeObject typeobj = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.complete = {
      ._d = DDS_XTypes_TK_BITSET,
      ._u.bitset_type = {
        .bitset_flags = 0x8000u
      }
    }
  };
  ddsrt_strlcpy (typeobj._u.complete._u.bitset_type.header.detail.type_name, "InvalidBitsetHash",
      sizeof (typeobj._u.complete._u.bitset_type.header.detail.type_name));

  ddsi_typeid_t typeid;
  dds_return_t ret = ddsi_typeobj_get_hash_id (&typeobj, &typeid);
  CU_ASSERT_EQ (ret, DDS_RETCODE_BAD_PARAMETER);
  if (ret == DDS_RETCODE_OK)
    ddsi_typeid_fini (&typeid);
}

CU_Test (ddsc_typewrap, invalid_struct_typeobject, .init = typewrap_init, .fini = typewrap_fini)
{
  const struct struct_member duplicate_adjacent[] = {
    { "duplicate_adjacent_a", 1 },
    { "duplicate_adjacent_b", 1 },
    { "duplicate_adjacent_c", 2 }
  };
  check_struct_typeobject ("DuplicateAdjacentStructMember", duplicate_adjacent,
      sizeof (duplicate_adjacent) / sizeof (duplicate_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct struct_member duplicate_unsorted[] = {
    { "duplicate_unsorted_a", 7 },
    { "duplicate_unsorted_b", 2 },
    { "duplicate_unsorted_c", 5 },
    { "duplicate_unsorted_d", 2 }
  };
  check_struct_typeobject ("DuplicateUnsortedStructMember", duplicate_unsorted,
      sizeof (duplicate_unsorted) / sizeof (duplicate_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct struct_member duplicate_run[] = {
    { "duplicate_run_a", 6 },
    { "duplicate_run_b", 2 },
    { "duplicate_run_c", 2 },
    { "duplicate_run_d", 5 },
    { "duplicate_run_e", 2 }
  };
  check_struct_typeobject ("DuplicateRunStructMember", duplicate_run,
      sizeof (duplicate_run) / sizeof (duplicate_run[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct struct_member valid_member_ids[] = {
    { "valid_first", 1 },
    { "valid_middle", 12 },
    { "valid_last", 27 }
  };
  check_struct_typeobject ("ValidStructMemberIds", valid_member_ids,
      sizeof (valid_member_ids) / sizeof (valid_member_ids[0]), DDS_RETCODE_OK);
}

CU_Test (ddsc_typewrap, union_member_labels, .init = typewrap_init, .fini = typewrap_fini)
{
  int32_t label = 1;
  struct DDS_XTypes_CompleteUnionMember complete_members[2] = {
    { .common = { .member_id = 0, .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
        .type_id._d = DDS_XTypes_TK_UINT8, .label_seq = { ._length = 1, ._buffer = &label } },
      .detail.name = "a" },
    { .common = { .member_id = 1, .member_flags = DDS_XTypes_TRY_CONSTRUCT1,
        .type_id._d = DDS_XTypes_TK_UINT64 }, .detail.name = "b" }
  };
  struct DDS_XTypes_MinimalUnionMember minimal_members[2] = {
    { .common = complete_members[0].common, .detail.name_hash = { 1 } },
    { .common = complete_members[1].common, .detail.name_hash = { 2 } }
  };

  /* Cover both imported representations, including an entirely empty label
     set. An unlabeled member is valid only when it is the default branch. */
  for (uint32_t first = 0; first < 2; first++)
  {
    for (uint32_t is_default = 0; is_default < 2; is_default++)
    {
      complete_members[1].common.member_flags = DDS_XTypes_TRY_CONSTRUCT1 | (is_default ? DDS_XTypes_IS_DEFAULT : 0);
      minimal_members[1].common.member_flags = complete_members[1].common.member_flags;
      struct DDS_XTypes_TypeObject complete = {
        ._d = DDS_XTypes_EK_COMPLETE,
        ._u.complete = {
          ._d = DDS_XTypes_TK_UNION,
          ._u.union_type = {
            .union_flags = DDS_XTypes_IS_FINAL,
            .header.detail.type_name = "UnionMemberLabels",
            .discriminator.common = { .member_flags = DDS_XTypes_TRY_CONSTRUCT1, .type_id._d = DDS_XTypes_TK_UINT32 },
            .member_seq = { ._length = 2 - first, ._buffer = complete_members + first }
          }
        }
      };
      struct DDS_XTypes_TypeObject minimal = {
        ._d = DDS_XTypes_EK_MINIMAL,
        ._u.minimal = {
          ._d = DDS_XTypes_TK_UNION,
          ._u.union_type = {
            .union_flags = DDS_XTypes_IS_FINAL,
            .discriminator.common = complete._u.complete._u.union_type.discriminator.common,
            .member_seq = { ._length = 2 - first, ._buffer = minimal_members + first }
          }
        }
      };
      const dds_return_t expected = is_default ? DDS_RETCODE_OK : DDS_RETCODE_BAD_PARAMETER;
      check_typeobject (&complete, expected);
      check_typeobject (&minimal, expected);
    }
  }
}

CU_Test (ddsc_typewrap, invalid_union_typeobject, .init = typewrap_init, .fini = typewrap_fini)
{
  const struct union_member duplicate_adjacent[] = {
    { "duplicate_adjacent_a", 1, 1 },
    { "duplicate_adjacent_b", 1, 2 },
    { "duplicate_adjacent_c", 2, 3 }
  };
  check_final_union_typeobject ("DuplicateAdjacentUnionMember", DDS_XTypes_TK_INT32, duplicate_adjacent,
      sizeof (duplicate_adjacent) / sizeof (duplicate_adjacent[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct union_member duplicate_unsorted[] = {
    { "duplicate_unsorted_a", 7, 1 },
    { "duplicate_unsorted_b", 2, 2 },
    { "duplicate_unsorted_c", 5, 3 },
    { "duplicate_unsorted_d", 2, 4 }
  };
  check_final_union_typeobject ("DuplicateUnsortedUnionMember", DDS_XTypes_TK_INT32, duplicate_unsorted,
      sizeof (duplicate_unsorted) / sizeof (duplicate_unsorted[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct union_member duplicate_run[] = {
    { "duplicate_run_a", 6, 1 },
    { "duplicate_run_b", 2, 2 },
    { "duplicate_run_c", 2, 3 },
    { "duplicate_run_d", 5, 4 },
    { "duplicate_run_e", 2, 5 }
  };
  check_final_union_typeobject ("DuplicateRunUnionMember", DDS_XTypes_TK_INT32, duplicate_run,
      sizeof (duplicate_run) / sizeof (duplicate_run[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct union_member overlapping_labels[] = {
    { "overlapping_label_a", 1, 1 },
    { "overlapping_label_b", 2, 1 },
    { "overlapping_label_c", 3, 3 }
  };
  check_final_union_typeobject ("OverlappingUnionLabels", DDS_XTypes_TK_INT32, overlapping_labels,
      sizeof (overlapping_labels) / sizeof (overlapping_labels[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct union_member label_outside_discriminator_range[] = {
    { "label_range_a", 1, INT8_MIN },
    { "label_range_b", 2, INT8_MAX },
    { "label_range_c", 3, (int32_t) INT8_MAX + 1 }
  };
  check_final_union_typeobject ("LabelOutsideDiscriminatorRange", DDS_XTypes_TK_INT8, label_outside_discriminator_range,
      sizeof (label_outside_discriminator_range) / sizeof (label_outside_discriminator_range[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct enum_literal sparse_enum[] = {
    { "sparse_a", 1 },
    { "sparse_b", 3 },
    { "sparse_c", 7 }
  };
  const struct union_member valid_enum_labels[] = {
    { "valid_enum_a", 1, 1 },
    { "valid_enum_b", 2, 3 },
    { "valid_enum_c", 3, 7 }
  };
  check_union_enum_typeobject ("ValidEnumDiscriminatorLabels", "ValidEnumDiscriminator", 4, sparse_enum,
      sizeof (sparse_enum) / sizeof (sparse_enum[0]), valid_enum_labels,
      sizeof (valid_enum_labels) / sizeof (valid_enum_labels[0]), DDS_RETCODE_OK);

  const struct union_member undefined_enum_label[] = {
    { "undefined_enum_a", 1, 1 },
    { "undefined_enum_b", 2, 2 },
    { "undefined_enum_c", 3, 7 }
  };
  check_union_enum_typeobject ("UndefinedEnumDiscriminatorLabel", "UndefinedEnumDiscriminator", 4, sparse_enum,
      sizeof (sparse_enum) / sizeof (sparse_enum[0]), undefined_enum_label,
      sizeof (undefined_enum_label) / sizeof (undefined_enum_label[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag sparse_bitmask[] = {
    { "sparse_bit_a", 0 },
    { "sparse_bit_b", 2 },
    { "sparse_bit_c", 4 }
  };
  const struct union_member valid_bitmask_labels[] = {
    { "valid_bitmask_a", 1, 1 },
    { "valid_bitmask_b", 2, 4 },
    { "valid_bitmask_c", 3, 17 }
  };
  check_union_bitmask_typeobject ("ValidBitmaskDiscriminatorLabels", "ValidBitmaskDiscriminator", 5, sparse_bitmask,
      sizeof (sparse_bitmask) / sizeof (sparse_bitmask[0]), valid_bitmask_labels,
      sizeof (valid_bitmask_labels) / sizeof (valid_bitmask_labels[0]), DDS_RETCODE_OK);

  const struct union_member undefined_bitmask_bit[] = {
    { "undefined_bitmask_a", 1, 1 },
    { "undefined_bitmask_b", 2, 2 },
    { "undefined_bitmask_c", 3, 16 }
  };
  check_union_bitmask_typeobject ("UndefinedBitmaskDiscriminatorBit", "UndefinedBitmaskDiscriminator", 5, sparse_bitmask,
      sizeof (sparse_bitmask) / sizeof (sparse_bitmask[0]), undefined_bitmask_bit,
      sizeof (undefined_bitmask_bit) / sizeof (undefined_bitmask_bit[0]), DDS_RETCODE_BAD_PARAMETER);

  const struct bitflag high_bitmask[] = {
    { "high_bit_a", 0 },
    { "high_bit_b", 31 }
  };
  const struct union_member high_bitmask_labels[] = {
    { "high_bitmask_a", 1, 1 },
    { "high_bitmask_b", 2, INT32_MIN }
  };
  check_union_bitmask_typeobject ("HighBitmaskDiscriminatorLabels", "HighBitmaskDiscriminator", 32, high_bitmask,
      sizeof (high_bitmask) / sizeof (high_bitmask[0]), high_bitmask_labels,
      sizeof (high_bitmask_labels) / sizeof (high_bitmask_labels[0]), DDS_RETCODE_OK);

  const struct DDS_XTypes_TypeIdentifier unresolved_enum_discriminator = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.equivalence_hash = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 }
  };
  const struct union_member unresolved_enum_labels[] = {
    { "unresolved_enum_a", 1, 1 },
    { "unresolved_enum_b", 2, 2 },
    { "unresolved_enum_c", 3, 7 }
  };
  check_union_discriminator_typeobject ("UnresolvedEnumDiscriminatorLabels", &unresolved_enum_discriminator,
      unresolved_enum_labels, sizeof (unresolved_enum_labels) / sizeof (unresolved_enum_labels[0]), DDS_RETCODE_OK);

  const struct DDS_XTypes_TypeIdentifier unresolved_bitmask_discriminator = {
    ._d = DDS_XTypes_EK_COMPLETE,
    ._u.equivalence_hash = { 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2 }
  };
  const struct union_member unresolved_bitmask_labels[] = {
    { "unresolved_bitmask_a", 1, 1 },
    { "unresolved_bitmask_b", 2, 2 },
    { "unresolved_bitmask_c", 3, INT32_MIN }
  };
  check_union_discriminator_typeobject ("UnresolvedBitmaskDiscriminatorLabels", &unresolved_bitmask_discriminator,
      unresolved_bitmask_labels, sizeof (unresolved_bitmask_labels) / sizeof (unresolved_bitmask_labels[0]), DDS_RETCODE_OK);

  const struct union_member valid_member_ids[] = {
    { "valid_first", 1, 1 },
    { "valid_middle", 12, 2 },
    { "valid_last", 27, 3 }
  };
  check_final_union_typeobject ("ValidUnionMemberIds", DDS_XTypes_TK_INT32, valid_member_ids,
      sizeof (valid_member_ids) / sizeof (valid_member_ids[0]), DDS_RETCODE_OK);

  const struct union_member legacy_zero_member_id[] = {
    { "legacy_zero", 0, 1 },
    { "legacy_next", 1, 2 }
  };
  check_union_typeobject ("FinalUnionMemberIdZero", DDS_XTypes_TK_INT32, legacy_zero_member_id,
      sizeof (legacy_zero_member_id) / sizeof (legacy_zero_member_id[0]), DDS_XTypes_IS_FINAL, DDS_RETCODE_OK);
  check_union_typeobject ("AppendableUnionMemberIdZero", DDS_XTypes_TK_INT32, legacy_zero_member_id,
      sizeof (legacy_zero_member_id) / sizeof (legacy_zero_member_id[0]), DDS_XTypes_IS_APPENDABLE, DDS_RETCODE_OK);
  check_union_typeobject ("MutableUnionMemberIdZero", DDS_XTypes_TK_INT32, legacy_zero_member_id,
      sizeof (legacy_zero_member_id) / sizeof (legacy_zero_member_id[0]), DDS_XTypes_IS_MUTABLE, DDS_RETCODE_BAD_PARAMETER);
}

CU_Test (ddsc_typewrap, strong_assignability_hash_identified_sequence, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type integer = { .refc = 1, .xt = { .kind = DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE,
    ._d = DDS_XTypes_TK_INT32, .id.x._d = DDS_XTypes_TK_INT32 } };
  struct xt_struct_member value = { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &integer };
  struct ddsi_type element[2], sequence[2], outer[2];
  ddsi_xt_get_namehash (value.detail.name_hash, "value");
  ddsrt_strlcpy (value.detail.name, "value", sizeof (value.detail.name));

  for (uint8_t i = 0; i < 2; i++)
  {
    const bool minimal = i == 0;
    const ddsi_typeid_kind_t kind = minimal ? DDSI_TYPEID_KIND_MINIMAL : DDSI_TYPEID_KIND_COMPLETE;
    init_assignability_struct (&element[i], i, DDS_XTypes_IS_FINAL, 1, &value);
    ddsi_xt_get_typeid_impl (&element[i].xt, &element[i].xt.id.x, kind);
    element[i].xt.kind = kind;

    /* The collection's TypeObject determines its hash identifier. Ordinary
       element flags are also legal on a hash-identified collection. */
    struct DDS_XTypes_TypeObject object = {0};
    const DDS_XTypes_CommonCollectionElement common = {
      .element_flags = DDS_XTypes_TRY_CONSTRUCT1, .type = element[i].xt.id.x
    };
    if (minimal)
    {
      object._d = DDS_XTypes_EK_MINIMAL;
      object._u.minimal._d = DDS_XTypes_TK_SEQUENCE;
      object._u.minimal._u.sequence_type.element.common = common;
    }
    else
    {
      object._d = DDS_XTypes_EK_COMPLETE;
      object._u.complete._d = DDS_XTypes_TK_SEQUENCE;
      object._u.complete._u.sequence_type.element.common = common;
    }
    sequence[i] = (struct ddsi_type) { .refc = 1, .xt = { .kind = kind, ._d = DDS_XTypes_TK_SEQUENCE,
      ._u.seq.c = { .element_flags = common.element_flags, .element_type = &element[i] } } };
    CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&object, &sequence[i].xt.id), DDS_RETCODE_OK);
    init_assignability_sequence (&outer[i], &sequence[i], (uint8_t) (i + 1), minimal);
  }

  /* Different outer bounds force a strong check of the inner sequences.
     Their final element makes both non-delimited, so minimal equivalence
     is the only way either comparison can succeed. */
  const dds_type_consistency_enforcement_qospolicy_t tce = { .kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION,
    .ignore_sequence_bounds = true };
  struct ddsi_non_assignability_reason reason;
  CU_ASSERT (ddsi_xt_is_assignable_from (gv, &outer[0].xt, &outer[1].xt, &tce, &reason, 0));
  CU_ASSERT (ddsi_xt_is_assignable_from (gv, &outer[1].xt, &outer[0].xt, &tce, &reason, 0));
}

CU_TheoryDataPoints (ddsc_typewrap, union_default_discriminator_alias) = {
  CU_DataPoints (bool, false, true),
  CU_DataPoints (bool, false, true)
};

CU_Theory ((bool alias_first, bool label_on_default), ddsc_typewrap, union_default_discriminator_alias,
    .init = typewrap_init, .fini = typewrap_fini)
{
  struct DDS_XTypes_TypeObject alias_obj = { ._d = DDS_XTypes_EK_COMPLETE, ._u.complete = {
    ._d = DDS_XTypes_TK_ALIAS, ._u.alias_type = {
      .header.detail.type_name = "BoolAlias", .body.common.related_type._d = DDS_XTypes_TK_BOOLEAN
    } } };
  ddsi_typeid_t alias_id, union_id;
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&alias_obj, &alias_id), DDS_RETCODE_OK);

  /* The two labels cover Boolean. The default is reachable precisely when
     one of them belongs to the default member itself. */
  int32_t labels[] = { 0, 1 };
  struct DDS_XTypes_CompleteUnionMember members[] = {
    { .common = { .member_id = 1, .member_flags = DDS_XTypes_TRY_CONSTRUCT1, .type_id._d = DDS_XTypes_TK_INT32,
                  .label_seq = { ._length = label_on_default ? 1u : 2u, ._buffer = labels } }, .detail.name = "a" },
    { .common = { .member_id = 2, .member_flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_DEFAULT,
                  .type_id._d = DDS_XTypes_TK_INT32,
                  .label_seq = { ._length = label_on_default ? 1u : 0u, ._buffer = &labels[1] } }, .detail.name = "b" }
  };
  struct DDS_XTypes_TypeObject union_obj = { ._d = DDS_XTypes_EK_COMPLETE, ._u.complete = {
    ._d = DDS_XTypes_TK_UNION, ._u.union_type = {
      .union_flags = DDS_XTypes_IS_FINAL, .header.detail.type_name = "BoolUnion",
      .discriminator.common = { .member_flags = DDS_XTypes_TRY_CONSTRUCT1, .type_id = alias_id.x },
      .member_seq = { ._length = 2, ._buffer = members }
    } } };
  CU_ASSERT_EQ_FATAL (ddsi_typeobj_get_hash_id (&union_obj, &union_id), DDS_RETCODE_OK);

  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type *alias, *un;
  ddsrt_mutex_lock (&gv->typelib_lock);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &alias, &alias_id), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (ddsi_type_ref_id_locked (gv, &un, &union_id), DDS_RETCODE_OK);
  if (alias_first)
  {
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, alias, &alias_obj), DDS_RETCODE_OK);
    CU_ASSERT_EQ (alias->state, DDSI_TYPE_RESOLVED);
    CU_ASSERT_EQ (un->state, DDSI_TYPE_UNRESOLVED);
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, un, &union_obj), label_on_default ? DDS_RETCODE_OK : DDS_RETCODE_BAD_PARAMETER);
  }
  else
  {
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, un, &union_obj), DDS_RETCODE_OK);
    CU_ASSERT_EQ (un->state, DDSI_TYPE_PARTIAL_RESOLVED);
    CU_ASSERT_EQ (alias->state, DDSI_TYPE_UNRESOLVED);
    CU_ASSERT_EQ (ddsi_type_add_typeobj (gv, alias, &alias_obj), DDS_RETCODE_OK);
  }
  CU_ASSERT_EQ (alias->state, DDSI_TYPE_RESOLVED);
  CU_ASSERT_EQ (un->state, label_on_default ? DDSI_TYPE_RESOLVED : DDSI_TYPE_INVALID);
  ddsi_type_unref_locked (gv, un);
  ddsi_type_unref_locked (gv, alias);
  ddsrt_mutex_unlock (&gv->typelib_lock);
}

CU_Test (ddsc_typewrap, union_default_domain, .init = typewrap_init, .fini = typewrap_fini)
{
  struct ddsi_domaingv *gv = get_domaingv (participant);
  struct ddsi_type integer = { .xt._d = DDS_XTypes_TK_INT32 };
  struct ddsi_type disc = { .xt._d = DDS_XTypes_TK_INT8 };
  int32_t labels[256];
  for (uint32_t i = 0; i < 256; i++)
    labels[i] = INT8_MIN + (int32_t) i;
  struct xt_union_member members[] = {
    { .id = 1, .flags = DDS_XTypes_TRY_CONSTRUCT1, .type = &integer, .label_seq = { ._length = 256, ._buffer = labels } },
    { .id = 2, .flags = DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_IS_DEFAULT, .type = &integer }
  };
  struct ddsi_type un = { .xt = { .kind = DDSI_TYPEID_KIND_COMPLETE, ._d = DDS_XTypes_TK_UNION, ._u.union_type = {
    .flags = DDS_XTypes_IS_FINAL, .disc_type = &disc, .disc_flags = DDS_XTypes_TRY_CONSTRUCT1,
    .members = { .length = 1, .seq = members } } } };
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK); /* full coverage without default */
  un.xt._u.union_type.members.length = 2;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_BAD_PARAMETER);
  members[0].label_seq._length--;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);
  disc.xt._d = DDS_XTypes_TK_INT64;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);

  /* Only the two enumerators and the four combinations of the two declared
     flags matter, regardless of the storage width or gaps in their values. */
  struct xt_enum_literal literals[] = { { .value = 0 }, { .value = 4, .detail.name_hash = { 1 } } };
  disc.xt.kind = DDSI_TYPEID_KIND_COMPLETE;
  disc.xt._d = DDS_XTypes_TK_ENUM;
  disc.xt._u.enum_type = (struct xt_enum) { .flags = DDS_XTypes_IS_FINAL, .bit_bound = 8,
    .literals = { .length = 2, .seq = literals } };
  labels[0] = 0; labels[1] = 4;
  members[0].label_seq._length = 2;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_BAD_PARAMETER);
  members[0].label_seq._length--;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);

  struct xt_bitflag flags[] = { { .position = 0 }, { .position = 2, .detail.name_hash = { 1 } } };
  disc.xt._d = DDS_XTypes_TK_BITMASK;
  disc.xt._u.bitmask = (struct xt_bitmask) { .flags = DDS_XTypes_IS_FINAL, .bit_bound = 64,
    .bitflags = { .length = 2, .seq = flags } };
  labels[2] = 1; labels[3] = 5;
  members[0].label_seq._length = 4;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_BAD_PARAMETER);
  members[0].label_seq._length--;
  CU_ASSERT_EQ (ddsi_xt_validate (gv, &un), DDS_RETCODE_OK);
}
