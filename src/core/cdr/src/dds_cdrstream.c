// Copyright(c) 2006 to 2022 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <assert.h>
#include <string.h>
#include <ctype.h>
#include <stdint.h>
#include <wchar.h>

#include "dds/ddsrt/endian.h"
#include "dds/ddsrt/md5.h"
#include "dds/ddsrt/mh3.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/static_assert.h"
#include "dds/cdr/dds_cdrstream.h"
#include "dds/ddsc/dds_data_type_properties.h"

typedef struct restrict_ostream_base {
  unsigned char * restrict m_buffer;
  uint32_t m_size;          /* Buffer size */
  uint32_t m_index;         /* Read/write offset from start of buffer */
  enum dds_cdr_enc_version m_xcdr_version;  /* XCDR version to use for serializing data */
  uint32_t m_align_off;
} restrict_ostream_base_t;

// We memcpy a dds_ostream(|BE|LE)_t * to a restrict_ostream(|BE|LE)_t *, so
// a minimal verification that the memory layout of a dds_ostream is a prefix
// of that of restrict_ostream seems like a good idea.
DDSRT_STATIC_ASSERT(
  sizeof (restrict_ostream_base_t) >= sizeof (dds_ostream_t) &&
  offsetof (restrict_ostream_base_t, m_buffer) == offsetof (dds_ostream_t, m_buffer) &&
  offsetof (restrict_ostream_base_t, m_size) == offsetof (dds_ostream_t, m_size) &&
  offsetof (restrict_ostream_base_t, m_index) == offsetof (dds_ostream_t, m_index) &&
  offsetof (restrict_ostream_base_t, m_xcdr_version) == offsetof (dds_ostream_t, m_xcdr_version));

typedef struct restrict_ostream {
  restrict_ostream_base_t x;
} restrict_ostream_t;

typedef struct restrict_ostreamBE {
  restrict_ostream_base_t x;
} restrict_ostreamBE_t;

typedef struct restrict_ostreamLE {
  restrict_ostream_base_t x;
} restrict_ostreamLE_t;

#define TOKENPASTE(a, b) a ## b
#define TOKENPASTE2(a, b) TOKENPASTE(a, b)
#define TOKENPASTE3(a, b, c) TOKENPASTE2(a, TOKENPASTE2(b, c))

#define NAME_BYTE_ORDER(name) TOKENPASTE2(name, NAME_BYTE_ORDER_EXT)
#define NAME2_BYTE_ORDER(prefix, postfix) TOKENPASTE3(prefix, NAME_BYTE_ORDER_EXT, postfix)
#define DDS_OSTREAM_T TOKENPASTE3(dds_ostream, NAME_BYTE_ORDER_EXT, _t)
#define RESTRICT_OSTREAM_T TOKENPASTE3(restrict_ostream, NAME_BYTE_ORDER_EXT, _t)

#define EMHEADER_FLAG_MASK            0x80000000u
#define EMHEADER_FLAG_MUSTUNDERSTAND  (1u << 31)
#define EMHEADER_LENGTH_CODE_MASK     0x70000000u
#define EMHEADER_LENGTH_CODE(x)       (((x) & EMHEADER_LENGTH_CODE_MASK) >> 28)
#define EMHEADER_MEMBERID_MASK        0x0fffffffu
#define EMHEADER_MEMBERID(x)          ((x) & EMHEADER_MEMBERID_MASK)

#define XCDR1_MAX_ALIGN 8
#define XCDR2_MAX_ALIGN 4

/* Length code as defined in section 7.4.3.4.2 of the XTypes spec. Values 4..7 indicate
   that the 32 bits integer that follows the EMHEADER is used to get the length of the
   member. For length code value 4, this integer is added only for this purpose. For values
   5..7 the length of the member is re-used, which is at the first position of the
   member data.
*/
#define LENGTH_CODE_1B              0
#define LENGTH_CODE_2B              1
#define LENGTH_CODE_4B              2
#define LENGTH_CODE_8B              3
#define LENGTH_CODE_NEXTINT         4
#define LENGTH_CODE_ALSO_NEXTINT    5
#define LENGTH_CODE_ALSO_NEXTINT4   6
#define LENGTH_CODE_ALSO_NEXTINT8   7

#define ddsrt_to2u(n) (n)
#define ddsrt_to4u(n) (n)
#define ddsrt_to8u(n) (n)
#define to_BO2u NAME2_BYTE_ORDER(ddsrt_to, 2u)
#define to_BO4u NAME2_BYTE_ORDER(ddsrt_to, 4u)

#define dds_os_put1BO                                       NAME_BYTE_ORDER(dds_os_put1)
#define dds_os_put2BO                                       NAME_BYTE_ORDER(dds_os_put2)
#define dds_os_put4BO                                       NAME_BYTE_ORDER(dds_os_put4)
#define dds_os_put8BO                                       NAME_BYTE_ORDER(dds_os_put8)
#define dds_os_put16BO                                      NAME_BYTE_ORDER(dds_os_put16)
#define dds_os_reserve4BO                                   NAME_BYTE_ORDER(dds_os_reserve4)
#define dds_os_reserve8BO                                   NAME_BYTE_ORDER(dds_os_reserve8)
#define dds_ostreamBO_fini                                  NAME2_BYTE_ORDER(dds_ostream, _fini)
#define dds_stream_write_bstringBO                          NAME_BYTE_ORDER(dds_stream_write_bstring)
#define dds_stream_write_bwstringBO                         NAME_BYTE_ORDER(dds_stream_write_bwstring)
#define dds_stream_write_stringBO                           NAME_BYTE_ORDER(dds_stream_write_string)
#define dds_stream_write_wstringBO                          NAME_BYTE_ORDER(dds_stream_write_wstring)
#define dds_stream_write_wcharBO                            NAME_BYTE_ORDER(dds_stream_write_wchar)
#define dds_stream_write_seqBO                              NAME_BYTE_ORDER(dds_stream_write_seq)
#define dds_stream_write_arrBO                              NAME_BYTE_ORDER(dds_stream_write_arr)
#define dds_stream_write_bool_valueBO                       NAME_BYTE_ORDER(dds_stream_write_bool_value)
#define dds_stream_write_bool_arrBO                         NAME_BYTE_ORDER(dds_stream_write_bool_arr)
#define dds_stream_write_enum_valueBO                       NAME_BYTE_ORDER(dds_stream_write_enum_value)
#define dds_stream_write_enum_arrBO                         NAME_BYTE_ORDER(dds_stream_write_enum_arr)
#define dds_stream_write_bitmask_valueBO                    NAME_BYTE_ORDER(dds_stream_write_bitmask_value)
#define dds_stream_write_bitmask_arrBO                      NAME_BYTE_ORDER(dds_stream_write_bitmask_arr)
#define dds_stream_write_union_discriminantBO               NAME_BYTE_ORDER(dds_stream_write_union_discriminant)
#define dds_stream_write_union_case_valueBO                 NAME_BYTE_ORDER(dds_stream_write_union_case_value)
#define dds_stream_write_xcdr2_mutable_union_memberBO       NAME_BYTE_ORDER(dds_stream_write_xcdr2_mutable_union_member)
#define dds_stream_write_mutable_union_disc_valueBO         NAME_BYTE_ORDER(dds_stream_write_mutable_union_disc_value)
#define dds_stream_write_mutable_union_case_valueBO         NAME_BYTE_ORDER(dds_stream_write_mutable_union_case_value)
#define dds_stream_write_mutable_uniBO                      NAME_BYTE_ORDER(dds_stream_write_mutable_uni)
#define dds_stream_write_uniBO                              NAME_BYTE_ORDER(dds_stream_write_uni)
#define dds_stream_write_with_midBO                         NAME_BYTE_ORDER(dds_stream_write_with_mid)
#define dds_stream_writeBO                                  NAME_BYTE_ORDER(dds_stream_write)
#define dds_stream_write_implBO                             NAME_BYTE_ORDER(dds_stream_write_impl)
#define dds_stream_write_xcdr1_paramheaderBO                NAME_BYTE_ORDER(dds_stream_write_xcdr1_paramheader)
#define dds_stream_write_xcdr1_paramheader_closeBO          NAME_BYTE_ORDER(dds_stream_write_xcdr1_paramheader_closeBO)
#define dds_stream_write_xcdr1_param_list_endBO             NAME_BYTE_ORDER(dds_stream_write_xcdr1_param_list_end)
#define dds_stream_write_adrBO                              NAME_BYTE_ORDER(dds_stream_write_adr)
#define dds_stream_write_plcBO                              NAME_BYTE_ORDER(dds_stream_write_plc)
#define dds_stream_write_xcdr1_plBO                         NAME_BYTE_ORDER(dds_stream_write_xcdr1_pl)
#define dds_stream_write_xcdr2_plBO                         NAME_BYTE_ORDER(dds_stream_write_xcdr2_pl)
#define dds_stream_write_pl_memberlistBO                    NAME_BYTE_ORDER(dds_stream_write_pl_memberlist)
#define dds_stream_write_xcdr1_pl_memberBO                  NAME_BYTE_ORDER(dds_stream_write_xcdr1_pl_member)
#define dds_stream_write_xcdr2_pl_memberBO                  NAME_BYTE_ORDER(dds_stream_write_xcdr2_pl_member)
#define dds_stream_write_delimitedBO                        NAME_BYTE_ORDER(dds_stream_write_delimited)
#define dds_stream_write_keyBO                              NAME_BYTE_ORDER(dds_stream_write_key)
#define dds_stream_write_keyBO_restrict                     NAME2_BYTE_ORDER(dds_stream_write_key, _restrict)
#define dds_stream_write_keyBO_impl                         NAME2_BYTE_ORDER(dds_stream_write_key, _impl)
#define dds_stream_to_BO_insitu                             NAME2_BYTE_ORDER(dds_stream_to_, _insitu)
#define dds_stream_extract_keyBO_from_data_restrict         NAME2_BYTE_ORDER(dds_stream_extract_key, _from_data_restrict)
#define dds_stream_extract_keyBO_from_data                  NAME2_BYTE_ORDER(dds_stream_extract_key, _from_data)
#define dds_stream_extract_keyBO_from_data1                 NAME2_BYTE_ORDER(dds_stream_extract_key, _from_data1)
#define dds_stream_extract_keyBO_from_data_adr              NAME2_BYTE_ORDER(dds_stream_extract_key, _from_data_adr)
#define dds_stream_extract_keyBO_from_key_prim_op           NAME2_BYTE_ORDER(dds_stream_extract_key, _from_key_prim_op)
#define dds_stream_extract_keyBO_from_key_impl              NAME2_BYTE_ORDER(dds_stream_extract_key, _from_key_impl)
#define dds_stream_extract_keyBO_from_key_optimized         NAME2_BYTE_ORDER(dds_stream_extract_key, _from_key_optimized)
#define dds_stream_extract_keyBO_from_key                   NAME2_BYTE_ORDER(dds_stream_extract_key, _from_key)

struct key_size_path {
  const uint32_t *element_ops;
  const struct key_size_path *parent;
};

struct keyholder_builder {
  struct dds_cdrstream_desc_mid_table *table;
  const struct dds_cdrstream_allocator *allocator;
  dds_return_t ret;
};

struct key_props {
  const struct dds_cdrstream_desc_mid_table *mid_table; /* canonical KeyHash sizing */
  struct keyholder_builder *builder; /* prepare projected struct layouts on descriptor initialization */
  const struct key_size_path *path;
  struct ddsrt_ehh *union_arms;
  uint32_t sz_xcdrv1;
  uint32_t sz_xcdrv2;
  uint32_t supported_data_representations;
  bool is_appendable;
  bool is_mutable;
  bool is_sequence;
  bool is_array_nonprim;
  bool is_union;
  bool stripped_union_header;
  bool has_key_leaf;
};

/* A selected union is a value reached from a keyed member, an element, or
   a selected case. Its discriminator's KEY flag selects its projection. */
enum cdr_member_scope {
  CDR_FIELDS,
  CDR_PL_MEMBER,
  CDR_SELECTED_UNION
};

enum cdr_data_kind {
  CDR_KIND_DATA,
  CDR_KIND_KEY,
  CDR_KIND_KEYHASH
};

#define DDS_TOPIC_KEY_USE_REGULAR (DDS_TOPIC_KEY_APPENDABLE | DDS_TOPIC_KEY_MUTABLE | DDS_TOPIC_KEY_SEQUENCE | DDS_TOPIC_KEY_ARRAY_NONPRIM | DDS_TOPIC_KEY_UNION)

/**
 * @brief Indicates if the sample data is initialized
 *
 * While deserializing a key or sample, the sample data state is passed in recursive
 * calls to read functions. This state indicates if the sample data for the current
 * scope is initialized or uninitialized. When the state is uninitialized, the
 * sample data within the current scope may not be read. See also the comment in
 * @ref stream_union_switch_case.
 */
enum sample_data_state {
  SAMPLE_DATA_INITIALIZED,
  SAMPLE_DATA_UNINITIALIZED,
  /* Default an omitted union arm without allocating any non-key storage. */
  SAMPLE_DATA_KEY_DEFAULT
};

struct dds_cdrstream_ops_info {
  const uint32_t *toplevel_op;
  const uint32_t *ops_end;
  dds_data_type_properties_t data_types;
  uint32_t supported_data_representations;
  uint32_t descriptor_flags;
  bool mutable_member_counts_within_limit;
  bool ops_valid; /* false if an instruction is malformed or not allowed in its position */
  struct ddsrt_ehh *union_arms;
};

enum tryconstruct {
  TC_REJECT,      // reject (treat as error) invalid content (i.e., for @final)
  TC_DISCARD,     // quietly discard samples with invalid content
  TC_TRIM,        // trim overly long sequences/strings
  TC_USE_DEFAULT  // replace by default value
};

#define NORMALIZE_MAX_DEPTH 100   // max nesting for recursive types in normalize (also limits TypeObject nesting)
#define KEYHASH_EMPTY_SEQUENCE_BYTES (64u * 1024u)
/* Descriptor initialization bounds each mutable type, including inherited
   members, so its required-member and duplicate-detection masks always fit. */
#define MUTABLE_MEMBER_LIMIT 512
#define MUTABLE_MEMBER_MASK_WORDS ((MUTABLE_MEMBER_LIMIT + 31) / 32)

struct normalize_state {
  unsigned char * restrict data;  // payload
  uint32_t size;                  // data[0 .. size-1] is valid
  uint32_t depth;                 // recursion depth for recursive types
  bool bswap;                     // whether byteswap is needed
  bool dheader;                   // whether size is constrained because of a dheader
  bool outside_key;               // a containing field or union arm is excluded from the topic key
  uint32_t max_align_lg2;         // lg2 of max align in stream (3 for XCDR1, 2 for XCDR2)
  enum dds_cdr_enc_version xcdr_version; // CDR version (XCDR1 or XCDR2)
  enum cdr_data_kind cdr_kind;    // key or data
  uint32_t normalize_flags;
  uint32_t *empty_sequence_budget; // shared by nested scopes during direct KeyHash recovery
  uint32_t *sequence_element_size; // native bytes including any external aggregate members
  const struct dds_cdrstream_desc_mid_table *mid_table;
#ifndef NDEBUG
  const void *stack_witness;
#endif
};

static const struct dds_cdrstream_desc_mid_table static_empty_mid_table = { .table = (struct ddsrt_hh *) &ddsrt_hh_empty, .op0 = NULL };

static const uint32_t *dds_stream_skip_adr_insns (uint32_t insn, const uint32_t *ops)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static const uint32_t *dds_stream_skip_insns_default (char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
  ddsrt_nonnull_all;

static void dds_stream_extract_key_from_data1 (dds_istream_t *is, restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table,
  const uint32_t *ops, uint32_t * restrict keys_remaining)
  ddsrt_nonnull_all;

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN
static void dds_stream_extract_keyBE_from_data1 (dds_istream_t *is, restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table,
  const uint32_t *ops, uint32_t * restrict keys_remaining)
  ddsrt_nonnull_all;
#endif

static enum dds_stream_normalize_result stream_normalize_data_impl (struct normalize_state const * restrict const st, uint32_t * restrict const off, const uint32_t **ops, enum cdr_member_scope scope)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static const uint32_t *dds_stream_read_impl (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
  ddsrt_nonnull_all;

static uint32_t dds_stream_enum_default_value (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, uint32_t max)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static bool dds_stream_enum_value_set (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, uint32_t max, const struct dds_cdrstream_desc_enum_value_set **set)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static bool dds_stream_enum_value_valid (const struct dds_cdrstream_desc_enum_value_set *set, uint32_t max, uint32_t val)
  ddsrt_attribute_warn_unused_result;

static uint32_t dds_stream_enum_value_image (const uint32_t *op, uint32_t val)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static uint32_t dds_stream_enum_value_from_image (const uint32_t *op, uint32_t image)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static bool dds_stream_enum_value_image_from_memory (const uint32_t *op, uint32_t val, uint32_t *image)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static enum tryconstruct tryconstruct_mode (uint32_t insn, bool for_subtype)
  ddsrt_attribute_warn_unused_result;

static const uint32_t *stream_free_sample_adr (uint32_t insn, void * restrict data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static const uint32_t *dds_stream_skip_adr_insns_default (uint32_t insn, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static const uint32_t *dds_stream_key_size (const uint32_t *ops, struct key_props *k, enum cdr_member_scope scope)
  ddsrt_nonnull_all;

static const uint32_t *dds_stream_free_sample_uni (char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
  ddsrt_nonnull_all;

static const uint32_t *dds_stream_write_implLE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2, 3, 4, 5));

static const uint32_t *dds_stream_write_implBE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2, 3, 4, 5));

#ifndef NDEBUG
typedef struct align { uint32_t a; } align_t;
#define ALIGN(n) ((n).a)
#else
typedef uint32_t align_t;
#define ALIGN(n) (n)
#endif

static inline align_t dds_cdr_get_align (enum dds_cdr_enc_version xcdr_version, uint32_t size)
{
#ifndef NDEBUG
#define MK_ALIGN(n) (struct align){(n)}
#else
#define MK_ALIGN(n) (n)
#endif
  if (size > 4)
    return xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2 ? MK_ALIGN(4) : MK_ALIGN(8);
  return MK_ALIGN(size);
#undef MK_ALIGN
}

ddsrt_nonnull_all
static void dds_ostream_grow (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t size)
{
  uint32_t needed = size + os->m_index;

  /* Reallocate on 4k boundry */

  uint32_t new_size = (needed & ~(uint32_t)0xfff) + 0x1000;
  uint8_t *old = os->m_buffer;

  os->m_buffer = allocator->realloc (old, new_size);
  os->m_size = new_size;
}

dds_ostream_t dds_ostream_from_buffer (void *buffer, size_t size, enum dds_cdr_enc_version xcdr_version)
{
  dds_ostream_t os;
  os.m_buffer = buffer;
  os.m_size = (uint32_t) size;
  os.m_index = 0;
  os.m_xcdr_version = xcdr_version;
  return os;
}

ddsrt_nonnull_all
static void dds_cdr_resize (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t l)
{
  if (os->m_size < l + os->m_index)
    dds_ostream_grow (os, allocator, l);
}

void dds_istream_init_well_formed (dds_istream_t *is, uint32_t size, const void *input, enum dds_cdr_enc_version xcdr_version)
{
  is->m_buffer = input;
  is->m_size = size;
  is->m_index = 0;
  is->m_xcdr_version = xcdr_version;
}

void dds_istream_init (dds_istream_t *is, uint32_t size, const void *input, enum dds_cdr_enc_version xcdr_version)
{
  dds_istream_init_well_formed (is, size, input, xcdr_version);
}

static void dds_istream_reset_empty (dds_istream_t *is, enum dds_cdr_enc_version xcdr_version)
{
  is->m_buffer = NULL;
  is->m_size = 0;
  is->m_index = 0;
  is->m_xcdr_version = xcdr_version;
}

void dds_ostream_init (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t size, enum dds_cdr_enc_version xcdr_version)
{
  os->m_buffer = size ? allocator->malloc (size) : NULL;
  os->m_size = size;
  os->m_index = 0;
  os->m_xcdr_version = xcdr_version;
}

void dds_ostreamLE_init (dds_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t size, enum dds_cdr_enc_version xcdr_version)
{
  dds_ostream_init (&os->x, allocator, size, xcdr_version);
}

void dds_ostreamBE_init (dds_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t size, enum dds_cdr_enc_version xcdr_version)
{
  dds_ostream_init (&os->x, allocator, size, xcdr_version);
}

void dds_istream_fini (dds_istream_t *is)
{
  (void) is;
}

void dds_ostream_fini (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator)
{
  if (os->m_size)
    allocator->free (os->m_buffer);
}

void dds_ostreamLE_fini (dds_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator)
{
  dds_ostream_fini (&os->x, allocator);
}

void dds_ostreamBE_fini (dds_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator)
{
  dds_ostream_fini (&os->x, allocator);
}

ddsrt_nonnull_all
static void dds_cdr_alignto (dds_istream_t *is, align_t a)
{
  is->m_index = (is->m_index + ALIGN(a) - 1) & ~(ALIGN(a) - 1);
  assert (is->m_index < is->m_size);
}

ddsrt_nonnull_all
static uint32_t dds_cdr_alignto_clear_and_resize_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, align_t a, uint32_t extra)
{
  const uint32_t m = (os->m_index - os->m_align_off) % ALIGN(a);
  if (m == 0)
  {
    dds_cdr_resize (os, allocator, extra);
    return 0;
  }
  else
  {
    const uint32_t pad = ALIGN(a) - m;
    dds_cdr_resize (os, allocator, pad + extra);
    for (uint32_t i = 0; i < pad; i++)
      os->m_buffer[os->m_index++] = 0;
    return pad;
  }
}

uint32_t dds_cdr_alignto4_clear_and_resize (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator)
{
  restrict_ostream_base_t ros;
  memcpy (&ros, os, sizeof (*os));
  ros.m_align_off = 0;
  uint32_t ret = dds_cdr_alignto_clear_and_resize_base (&ros, allocator, (align_t){4}, 0);
  memcpy (os, &ros, sizeof (*os));
  return ret;
}

ddsrt_nonnull_all
static uint8_t dds_is_get1 (dds_istream_t *is)
{
  assert (is->m_index < is->m_size);
  uint8_t v = *(is->m_buffer + is->m_index);
  is->m_index++;
  return v;
}

ddsrt_nonnull_all
static uint16_t dds_is_get2 (dds_istream_t *is)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 2));
  uint16_t v = * ((uint16_t *) (is->m_buffer + is->m_index));
  is->m_index += 2;
  return v;
}

ddsrt_nonnull_all
static uint32_t dds_is_get4 (dds_istream_t *is)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 4));
  uint32_t v = * ((uint32_t *) (is->m_buffer + is->m_index));
  is->m_index += 4;
  return v;
}

ddsrt_nonnull_all
static uint32_t dds_is_peek4 (dds_istream_t *is)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 4));
  uint32_t v = * ((uint32_t *) (is->m_buffer + is->m_index));
  return v;
}

ddsrt_nonnull_all
static uint64_t dds_is_get8 (dds_istream_t *is)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 8));
  size_t off_low = (DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN) ? 0 : 4, off_high = 4 - off_low;
  uint32_t v_low = * ((uint32_t *) (is->m_buffer + is->m_index + off_low)),
    v_high = * ((uint32_t *) (is->m_buffer + is->m_index + off_high));
  uint64_t v = (uint64_t) v_high << 32 | v_low;
  is->m_index += 8;
  return v;
}

ddsrt_nonnull_all
static ddsrt_uint128_t dds_is_get16 (dds_istream_t *is)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 8));
  ddsrt_uint128_t v;
  memcpy (&v, is->m_buffer + is->m_index, 16);
  is->m_index += 16;
  return v;
}

ddsrt_nonnull_all
static void dds_is_get_bytes (dds_istream_t *is, void * restrict b, uint32_t num, uint32_t elem_size)
{
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, elem_size));
  memcpy (b, is->m_buffer + is->m_index, num * elem_size);
  is->m_index += num * elem_size;
}

ddsrt_nonnull_all
static void dds_os_put1_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint8_t v)
{
  dds_cdr_resize (os, allocator, 1);
  *((uint8_t *) (os->m_buffer + os->m_index)) = v;
  os->m_index += 1;
}

ddsrt_nonnull_all
static void dds_os_put2_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint16_t v)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 2), 2);
  *((uint16_t *) (os->m_buffer + os->m_index)) = v;
  os->m_index += 2;
}

ddsrt_nonnull_all
static void dds_os_put4_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t v)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 4), 4);
  *((uint32_t *) (os->m_buffer + os->m_index)) = v;
  os->m_index += 4;
}

ddsrt_nonnull_all
static void dds_os_put8_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, uint64_t v)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 8), 8);
  size_t off_low = (DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN) ? 0 : 4, off_high = 4 - off_low;
  *((uint32_t *) (os->m_buffer + os->m_index + off_low)) = (uint32_t) v;
  *((uint32_t *) (os->m_buffer + os->m_index + off_high)) = (uint32_t) (v >> 32);
  os->m_index += 8;
}

ddsrt_nonnull_all
static void dds_os_put16_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, ddsrt_uint128_t v)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 8), 16);
  memcpy (os->m_buffer + os->m_index, &v, 16);
  os->m_index += 16;
}

ddsrt_nonnull_all
static uint32_t dds_os_reserve4_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 4), 4);
  os->m_index += 4;
  return os->m_index;
}

ddsrt_nonnull_all
static uint32_t dds_os_reserve8_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator)
{
  dds_cdr_alignto_clear_and_resize_base (os, allocator, dds_cdr_get_align (os->m_xcdr_version, 8), 8);
  os->m_index += 8;
  return os->m_index;
}

ddsrt_nonnull_all
static void dds_os_put1 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, uint8_t v)  { dds_os_put1_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put2 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, uint16_t v) { dds_os_put2_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put4 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t v) { dds_os_put4_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put8 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, uint64_t v) { dds_os_put8_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put16 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, ddsrt_uint128_t v) { dds_os_put16_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve4 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve4_base (&os->x, allocator); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve8 (restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve8_base (&os->x, allocator); }

ddsrt_nonnull_all
static void dds_os_put1LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, uint8_t v)  { dds_os_put1_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put2LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, uint16_t v) { dds_os_put2_base (&os->x, allocator, ddsrt_toLE2u (v)); }
ddsrt_nonnull_all
static void dds_os_put4LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t v) { dds_os_put4_base (&os->x, allocator, ddsrt_toLE4u (v)); }
ddsrt_nonnull_all
static void dds_os_put8LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, uint64_t v) { dds_os_put8_base (&os->x, allocator, ddsrt_toLE8u (v)); }
ddsrt_nonnull_all
static void dds_os_put16LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, ddsrt_uint128_t v) { dds_os_put16_base (&os->x, allocator, ddsrt_toLE16u (v)); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve4LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve4_base (&os->x, allocator); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve8LE (restrict_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve8_base (&os->x, allocator); }

ddsrt_nonnull_all
static void dds_os_put1BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, uint8_t v)  { dds_os_put1_base (&os->x, allocator, v); }
ddsrt_nonnull_all
static void dds_os_put2BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, uint16_t v) { dds_os_put2_base (&os->x, allocator, ddsrt_toBE2u (v)); }
ddsrt_nonnull_all
static void dds_os_put4BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, uint32_t v) { dds_os_put4_base (&os->x, allocator, ddsrt_toBE4u (v)); }
ddsrt_nonnull_all
static void dds_os_put8BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, uint64_t v) { dds_os_put8_base (&os->x, allocator, ddsrt_toBE8u (v)); }
ddsrt_nonnull_all
static void dds_os_put16BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, ddsrt_uint128_t v) { dds_os_put16_base (&os->x, allocator, ddsrt_toBE16u (v)); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve4BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve4_base (&os->x, allocator); }
ddsrt_nonnull_all
static uint32_t dds_os_reserve8BE (restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator) { return dds_os_reserve8_base (&os->x, allocator); }

ddsrt_nonnull_all
static void dds_stream_swap16_impl (uint16_t * const buf, uint32_t num)
{
  for (uint32_t i = 0; i < num; i++)
    buf[i] = ddsrt_bswap2u (buf[i]);
}

ddsrt_nonnull_all
static void dds_stream_swap32_impl (uint32_t * const buf, uint32_t num)
{
  for (uint32_t i = 0; i < num; i++)
    buf[i] = ddsrt_bswap4u (buf[i]);
}

ddsrt_nonnull_all
static void dds_stream_swap64_impl (uint32_t * const buf, uint32_t num)
{
  // Note: uint32_t because we are only guaranteed 4-byte alignment in the stream
  //
  // max size of sample is 4GB or thereabouts, so array or sequence can never have
  // more than 0.5G elements and we can safely multiply the index by 2
  for (uint32_t i = 0; i < num; i++)
  {
    uint32_t a = ddsrt_bswap4u (buf[2*i]);
    uint32_t b = ddsrt_bswap4u (buf[2*i+1]);
    buf[2*i] = b;
    buf[2*i+1] = a;
  }
}

ddsrt_nonnull_all
static void dds_stream_swap128_impl (uint32_t * const buf, uint32_t num)
{
  // Note: uint32_t because we are only guaranteed 4-byte alignment in the stream
  //
  // max size of sample is 4GB or thereabouts, so array or sequence can never have
  // more than 0.25G elements and we can safely multiply the index by 4
  for (uint32_t i = 0; i < num; i++)
  {
    uint32_t a = ddsrt_bswap4u (buf[4*i]);
    uint32_t b = ddsrt_bswap4u (buf[4*i+1]);
    uint32_t c = ddsrt_bswap4u (buf[4*i+2]);
    uint32_t d = ddsrt_bswap4u (buf[4*i+3]);
    buf[4*i] = d;
    buf[4*i+1] = c;
    buf[4*i+2] = b;
    buf[4*i+3] = a;
  }
}

ddsrt_nonnull_all
static void dds_stream_swap_impl (void * const vbuf, uint32_t size, uint32_t num)
{
  assert (size == 1 || size == 2 || size == 4 || size == 8 || size == 16);
  switch (size)
  {
    case 1: break;
    case 2: dds_stream_swap16_impl (vbuf, num); break;
    case 4: dds_stream_swap32_impl (vbuf, num); break;
    case 8: dds_stream_swap64_impl (vbuf, num); break;
    case 16: dds_stream_swap128_impl (vbuf, num); break;
  }
}

ddsrt_nonnull_all
static void dds_stream_maybe_swap16 (struct normalize_state const * const st, uint32_t const * restrict const off, uint32_t num)
{
  if (st->bswap)
    dds_stream_swap16_impl ((uint16_t *) (st->data + *off), num);
}

ddsrt_nonnull_all
static void dds_stream_maybe_swap32 (struct normalize_state const * const st, uint32_t const * restrict const off, uint32_t num)
{
  if (st->bswap)
    dds_stream_swap32_impl ((uint32_t *) (st->data + *off), num);
}

ddsrt_nonnull_all
static void dds_stream_maybe_swap64 (struct normalize_state const * const st, uint32_t const * restrict const off, uint32_t num)
{
  if (st->bswap)
    dds_stream_swap64_impl ((uint32_t *) (st->data + *off), num);
}

ddsrt_nonnull_all
static void dds_stream_maybe_swap128 (struct normalize_state const * const st, uint32_t const * restrict const off, uint32_t num)
{
  if (st->bswap)
    dds_stream_swap128_impl ((uint32_t *) (st->data + *off), num);
}

ddsrt_nonnull_all
static void dds_os_put_bytes_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, const void *b, uint32_t l)
{
  dds_cdr_resize (os, allocator, l);
  memcpy (os->m_buffer + os->m_index, b, l);
  os->m_index += l;
}

ddsrt_nonnull ((1, 2, 3))
static void dds_os_put_bytes_aligned_base (restrict_ostream_base_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, uint32_t num, uint32_t elem_sz, align_t cdr_align, void **dst)
{
  const uint32_t sz = num * elem_sz;
  dds_cdr_alignto_clear_and_resize_base (os, allocator, cdr_align, sz);
  if (dst)
    *dst = os->m_buffer + os->m_index;
  memcpy (os->m_buffer + os->m_index, data, sz);
  os->m_index += sz;
}

static inline bool is_primitive_type (enum dds_stream_typecode type)
{
  return type <= DDS_SOP_VAL_8BY || type == DDS_SOP_VAL_BLN || type == DDS_SOP_VAL_WCHAR || type == DDS_SOP_VAL_16BY;
}

static inline bool is_primitive_or_enum_or_bitmask_type (enum dds_stream_typecode type)
{
  return is_primitive_type (type) || type == DDS_SOP_VAL_ENU || type == DDS_SOP_VAL_BMK;
}

static inline bool is_dheader_needed (enum dds_stream_typecode type, uint32_t xcdrv)
{
  return !is_primitive_type (type) && xcdrv == DDSI_RTPS_CDR_ENC_VERSION_2;
}

static uint32_t get_primitive_size (enum dds_stream_typecode type)
{
  DDSRT_STATIC_ASSERT (DDS_SOP_VAL_1BY == 1 && DDS_SOP_VAL_2BY == 2 && DDS_SOP_VAL_4BY == 3 && DDS_SOP_VAL_8BY == 4);
  assert (is_primitive_type (type));
  if (type <= DDS_SOP_VAL_8BY)
    return (uint32_t)1 << ((uint32_t) type - 1);
  else if (type == DDS_SOP_VAL_BLN)
    return 1;
  else if (type == DDS_SOP_VAL_WCHAR)
    return 2;
  else if (type == DDS_SOP_VAL_16BY)
    return 16;
  else
    abort ();
}

ddsrt_nonnull_all
static uint32_t get_collection_elem_size (uint32_t insn, const uint32_t *ops)
{
  switch (DDS_OP_SUBTYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
      return get_primitive_size (DDS_OP_SUBTYPE (insn));
    case DDS_SOP_VAL_ENU:
      return sizeof (uint32_t);
    case DDS_SOP_VAL_BMK:
      return DDS_OP_TYPE_SZ (insn);
    case DDS_SOP_VAL_STR:
      return sizeof (char *);
    case DDS_SOP_VAL_WSTR:
      return sizeof (wchar_t *);
    case DDS_SOP_VAL_WCHAR:
      return sizeof (wchar_t);
    case DDS_SOP_VAL_BWSTR:
      if (DDS_OP_TYPE (insn) == DDS_SOP_VAL_ARR)
        return ops[4] * (uint32_t) sizeof (wchar_t);
      break;
    case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU:
      if (DDS_OP_TYPE (insn) == DDS_SOP_VAL_ARR)
        return ops[4];
      break;
    case DDS_SOP_VAL_EXT:
      break;
  }
  abort ();
  return 0u;
}

ddsrt_nonnull_all
static uint32_t get_adr_type_size (uint32_t insn, const uint32_t *ops)
{
  uint32_t sz = 0;
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
      sz = get_primitive_size (DDS_OP_TYPE (insn));
      break;
    case DDS_SOP_VAL_ENU:
      sz = sizeof (uint32_t);
      break;
    case DDS_SOP_VAL_BMK:
      sz = DDS_OP_TYPE_SZ (insn);
      break;
    case DDS_SOP_VAL_STR:
      sz = sizeof (char *);
      break;
    case DDS_SOP_VAL_WSTR:
      sz = sizeof (wchar_t *);
      break;
    case DDS_SOP_VAL_WCHAR:
      sz = sizeof (wchar_t);
      break;
    case DDS_SOP_VAL_BST:
      sz = ops[2];
      break;
    case DDS_SOP_VAL_BWSTR:
      sz = ops[2] * (uint32_t) sizeof (wchar_t);
      break;
    case DDS_SOP_VAL_ARR:
    {
      uint32_t num = ops[2];
      uint32_t elem_sz = get_collection_elem_size (ops[0], ops);
      sz = num * elem_sz;
      break;
    }
    case DDS_SOP_VAL_SEQ:
    case DDS_SOP_VAL_BSQ:
      /* external sequence member is a pointer to a dds_sequence_t, so element size and
         sequence length are not relevant for the allocation size for the member */
      sz = sizeof (struct dds_sequence);
      break;
    case DDS_SOP_VAL_EXT:
      sz = ops[3];
      break;
    case DDS_SOP_VAL_UNI:
    case DDS_SOP_VAL_STU:
      /* for UNI and STU members are externally defined, so are using EXT type */
      abort ();
      break;
  }
  return sz;
}

ddsrt_nonnull_all
static uint32_t get_jeq4_type_size (const enum dds_stream_typecode valtype, const uint32_t *jeq_op)
{
  uint32_t sz = 0;
  switch (valtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
      sz = get_primitive_size (valtype);
      break;
    case DDS_SOP_VAL_ENU:
      sz = sizeof (uint32_t);
      break;
    case DDS_SOP_VAL_STR:
      sz = sizeof (char *);
      break;
    case DDS_SOP_VAL_WSTR:
      sz = sizeof (wchar_t *);
      break;
    case DDS_SOP_VAL_WCHAR:
      sz = sizeof (wchar_t);
      break;
    case DDS_SOP_VAL_BMK:
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_ARR: {
      const uint32_t *jsr_ops = jeq_op + DDS_OP_ADR_JSR (jeq_op[0]);
      sz = get_adr_type_size (jsr_ops[0], jsr_ops);
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_UNI:
      sz = jeq_op[3];
      break;
    case DDS_SOP_VAL_EXT:
      abort ();
      break;
  }
  return sz;
}

static bool type_has_subtype_or_members (enum dds_stream_typecode type)
{
  return type == DDS_SOP_VAL_SEQ || type == DDS_SOP_VAL_BSQ || type == DDS_SOP_VAL_ARR || type == DDS_SOP_VAL_UNI || type == DDS_SOP_VAL_STU;
}

static bool seq_is_bounded (enum dds_stream_typecode type)
{
  assert (type == DDS_SOP_VAL_SEQ || type == DDS_SOP_VAL_BSQ);
  return type == DDS_SOP_VAL_BSQ;
}

static inline bool bitmask_value_valid (uint64_t val, uint64_t bits)
{
  return (val & ~bits) == 0;
}

static inline uint64_t bitmask_bits_hl (uint32_t bits_h, uint32_t bits_l)
{
  return ((uint64_t) bits_h << 32) | bits_l;
}

static inline bool op_type_external (const uint32_t insn)
{
  uint32_t typeflags = DDS_OP_TYPE_FLAGS (insn);
  return (typeflags & DDS_OP_FLAG_EXT);
}

static inline bool op_type_optional (const uint32_t insn)
{
  uint32_t flags = DDS_OP_FLAGS (insn);
  return (flags & DDS_OP_FLAG_OPT);
}

static inline bool op_type_base (const uint32_t insn)
{
  uint32_t opflags = DDS_OP_FLAGS (insn);
  return (opflags & DDS_OP_FLAG_BASE);
}

static inline bool op_is_dlc (const uint32_t insn)
{
  return DDS_OP (insn) == DDS_OP_DLC;
}

static inline bool op_is_union_adr (const uint32_t insn)
{
  return DDS_OP (insn) == DDS_OP_ADR && DDS_OP_TYPE (insn) == DDS_SOP_VAL_UNI;
}

static inline bool union_has_serialized_case (uint32_t insn, enum cdr_data_kind cdr_kind)
{
  return cdr_kind == CDR_KIND_DATA || !(insn & DDS_OP_FLAG_KEY);
}

/* In a canonical key the union has final extensibility even when the sample
   representation uses a delimiter or parameter list. */
static inline const uint32_t *keyhash_union_body (const uint32_t *ops)
{
  if ((DDS_OP (*ops) == DDS_OP_DLC || DDS_OP (*ops) == DDS_OP_PLC) &&
      op_is_union_adr (ops[1]))
    return ops + 1;
  return ops;
}

/* EXT references may name a struct or a union. In a union value the UNI
   instruction covers the entire body, including its case subprograms. */
static inline const uint32_t *union_value_adr (const uint32_t *ops)
{
  const uint32_t *body = keyhash_union_body (ops);
  return op_is_union_adr (*body) && body[DDS_OP_ADR_JMP (body[3])] == DDS_OP_RTS ? body : NULL;
}

static inline enum cdr_member_scope key_scope_for_value (enum cdr_data_kind kind, const uint32_t *ops)
{
  return kind != CDR_KIND_DATA && union_value_adr (ops) != NULL ? CDR_SELECTED_UNION : CDR_FIELDS;
}

static inline enum cdr_member_scope key_scope_for_type (enum dds_stream_typecode type)
{
  return type == DDS_SOP_VAL_UNI ? CDR_SELECTED_UNION : CDR_FIELDS;
}

/* A delimiter opens the enclosed type. Its members follow that type's
   encoding even if the containing member belongs to a parameter list. */
static inline enum cdr_member_scope delimited_scope (enum cdr_member_scope scope)
{
  return scope == CDR_PL_MEMBER ? CDR_FIELDS : scope;
}

static inline bool member_is_selected_key (uint32_t insn, enum cdr_member_scope scope)
{
  return (insn & DDS_OP_FLAG_KEY) || (scope == CDR_SELECTED_UNION && op_is_union_adr (insn));
}

static inline const uint32_t *plc_unwrap_union_member (const uint32_t *ops)
{
  return DDS_OP (ops[0]) == DDS_OP_PLC && op_is_union_adr (ops[1]) ? ops + 1 : ops;
}

ddsrt_nonnull_all
static inline bool check_optimize_impl (enum dds_cdr_enc_version xcdr_version, const uint32_t *ops, uint32_t size, uint32_t num, uint32_t *off, uint32_t member_offs)
{
  align_t cdr_align = dds_cdr_get_align (xcdr_version, size);
  if (*off % ALIGN(cdr_align))
    *off += ALIGN(cdr_align) - (*off % ALIGN(cdr_align));
  if (member_offs + ops[1] != *off)
    return false;
  *off += num * size;
  return true;
}

ddsrt_nonnull_all
static uint32_t dds_stream_check_optimize1 (const struct dds_cdrstream_desc *desc, enum dds_cdr_enc_version xcdr_version, const uint32_t *ops, uint32_t off, uint32_t member_offs)
{
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    if (DDS_OP (insn) != DDS_OP_ADR)
      return 0;

    if (op_type_external (insn))
      return 0;

    switch (DDS_OP_TYPE (insn))
    {
      case DDS_SOP_VAL_BLN:
        // rejecting "memcpy" if there's a boolean, because we want to guarantee true comes out as 1, not something != 0
        return 0;
      case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
        if (!check_optimize_impl (xcdr_version, ops, get_primitive_size (DDS_OP_TYPE (insn)), 1, &off, member_offs))
          return 0;
        ops += 2;
        break;
      case DDS_SOP_VAL_ENU:
        if (DDS_OP_TYPE_SZ (insn) != 4 || !check_optimize_impl (xcdr_version, ops, sizeof (uint32_t), 1, &off, member_offs))
          return 0;
        ops += 3;
        break;
      case DDS_SOP_VAL_BMK:
        if (!check_optimize_impl (xcdr_version, ops, DDS_OP_TYPE_SZ (insn), 1, &off, member_offs))
          return 0;
        ops += 4;
        break;
      case DDS_SOP_VAL_ARR:
        switch (DDS_OP_SUBTYPE (insn))
        {
          case DDS_SOP_VAL_BLN:
            // rejecting "memcpy" if there's a boolean, because we want to guarantee true comes out as 1, not something != 0
            return 0;
          case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
            if (!check_optimize_impl (xcdr_version, ops, get_primitive_size (DDS_OP_SUBTYPE (insn)), ops[2], &off, member_offs))
              return 0;
            ops += 3;
            break;
          case DDS_SOP_VAL_ENU:
            if (xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2) /* xcdr2 arrays have a dheader for non-primitive types */
              return 0;
            if (DDS_OP_TYPE_SZ (insn) != 4 || !check_optimize_impl (xcdr_version, ops, sizeof (uint32_t), ops[2], &off, member_offs))
              return 0;
            ops += 4;
            break;
          case DDS_SOP_VAL_BMK:
            if (xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2) /* xcdr2 arrays have a dheader for non-primitive types */
              return 0;
            if (!check_optimize_impl (xcdr_version, ops, DDS_OP_TYPE_SZ (insn), ops[2], &off, member_offs))
              return 0;
            ops += 5;
            break;
          default:
            return 0;
        }
        break;
      case DDS_SOP_VAL_EXT: {
        const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
        const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
        if (DDS_OP_ADR_JSR (ops[2]) > 0)
          off = dds_stream_check_optimize1 (desc, xcdr_version, jsr_ops, off, member_offs + ops[1]);
        ops += jmp ? jmp : 3;
        break;
      }
      case DDS_SOP_VAL_SEQ:
      case DDS_SOP_VAL_BSQ:
      case DDS_SOP_VAL_STR:
      case DDS_SOP_VAL_BST:
      case DDS_SOP_VAL_WSTR:
      case DDS_SOP_VAL_BWSTR:
      case DDS_SOP_VAL_WCHAR:
      case DDS_SOP_VAL_STU:
      case DDS_SOP_VAL_UNI:
        return 0;
    }
  }
  return off;
#undef ALLOW_ENUM
}

ddsrt_nonnull_all
size_t dds_stream_check_optimize (const struct dds_cdrstream_desc *desc, enum dds_cdr_enc_version xcdr_version)
{
  if (desc->member_ids.enum_value_sets != NULL)
    return 0;
  size_t opt_size = dds_stream_check_optimize1 (desc, xcdr_version, desc->ops.ops, 0, 0);
  // off < desc can occur if desc->size includes "trailing" padding
  assert (opt_size <= desc->size);
  return opt_size;
}

#define XCDR1_REP DDS_DATA_REPRESENTATION_FLAG_XCDR1
#define XCDR2_REP DDS_DATA_REPRESENTATION_FLAG_XCDR2
#define XCDR12_REP (XCDR1_REP | XCDR2_REP)

/* Union labels may share an entire nested program. Each descriptor pass owns
   its cache, so a sizing result is valid for one representation and layout. */
struct union_arm_visit {
  const uint32_t *ops;
  uint32_t context;
  uint32_t end1, end2;
};

static uint32_t union_arm_hash (const void *v)
{
  const struct union_arm_visit *a = v;
  return ddsrt_mh3 (&a->ops, sizeof (a->ops), a->context);
}

static bool union_arm_equal (const void *va, const void *vb)
{
  const struct union_arm_visit *a = va, *b = vb;
  return a->ops == b->ops && a->context == b->context;
}

static struct ddsrt_ehh *union_arm_cache (struct ddsrt_ehh **cache, uint32_t nlabels)
{
  if (*cache == NULL && nlabels > 1)
    *cache = ddsrt_ehh_new (sizeof (struct union_arm_visit), 1, union_arm_hash, union_arm_equal);
  return *cache;
}

ddsrt_nonnull_all
static void dds_stream_get_ops_info1 (const uint32_t *ops, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_xcdr1_delimited_scope, uint32_t value_bound_xcdrv, uint32_t tail_bound_xcdrv, bool in_recursive);

ddsrt_nonnull_all
static const uint32_t *dds_stream_get_ops_info_seq (const uint32_t *ops, uint32_t insn, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_recursive)
{
  uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      ops += 2 + bound_op;
      break;
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
      info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
      info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
      ops += 2 + bound_op;
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU:
      ops += 3 + bound_op;
      break;
    case DDS_SOP_VAL_BMK:
      ops += 4 + bound_op;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
      info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
      info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
      /* fall through */
    case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
      uint32_t const * const jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
      if (ops + 4 + bound_op > info->ops_end)
        info->ops_end = ops + 4 + bound_op;
      bool recursive = DDS_OP_ADR_JSR (ops[3 + bound_op]) <= 0;
      if (!in_recursive)
        dds_stream_get_ops_info1 (jsr_ops, top_level_key_scope && !(subtype == DDS_SOP_VAL_UNI || subtype == DDS_SOP_VAL_STU), info, false, 0, 0, recursive);
      ops += (jmp ? jmp : (4 + bound_op)); /* FIXME: why would jmp be 0? */
      break;
    }
    case DDS_SOP_VAL_EXT:
      /* Not allowed as a subtype. Leaving ops in place stops the caller. */
      info->ops_valid = false;
      break;
  }
  if (ops > info->ops_end)
    info->ops_end = ops;
  return ops;
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_get_ops_info_arr (const uint32_t *ops, uint32_t insn, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_recursive)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR:       case DDS_SOP_VAL_16BY:
      ops += 3;
      break;
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
      info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
      info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
      ops += 3;
      break;
    case DDS_SOP_VAL_ENU:
      ops += 4;
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_BMK:
      ops += 5;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
      info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
      info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
      /* fall through */
    case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      if (ops + 5 > info->ops_end)
        info->ops_end = ops + 5;
      bool recursive = DDS_OP_ADR_JSR (ops[3]) <= 0;
      if (!in_recursive)
        dds_stream_get_ops_info1 (jsr_ops, top_level_key_scope && !(subtype == DDS_SOP_VAL_UNI || subtype == DDS_SOP_VAL_STU), info, false, 0, 0, recursive);
      ops += (jmp ? jmp : 5);
      break;
    }
    case DDS_SOP_VAL_EXT:
      /* Not allowed as a subtype. Leaving ops in place stops the caller. */
      info->ops_valid = false;
      break;
  }
  if (ops > info->ops_end)
    info->ops_end = ops;
  return ops;
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_get_ops_info_uni (const uint32_t *ops, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, uint32_t value_bound_xcdrv, uint32_t tail_bound_xcdrv, bool at_tail, bool in_recursive, bool mutable_union)
{
  const uint32_t union_bound_xcdrv = value_bound_xcdrv | (at_tail ? tail_bound_xcdrv : 0u);
  if (mutable_union)
    info->data_types |= DDS_DATA_TYPE_DEFAULTS_TO_XCDR2;
  const enum dds_stream_typecode disc_type = DDS_OP_SUBTYPE (*ops);
  const enum tryconstruct disc_tc = tryconstruct_mode (*ops, true);
  if ((disc_type == DDS_SOP_VAL_ENU || disc_type == DDS_SOP_VAL_BMK) && (disc_tc == TC_USE_DEFAULT || disc_tc == TC_TRIM))
  {
    info->supported_data_representations &= union_bound_xcdrv;
    if (!(info->supported_data_representations & XCDR1_REP))
      info->data_types |= DDS_DATA_TYPE_DEFAULTS_TO_XCDR2;
  }

  const uint32_t numcases = ops[2];
  const uint32_t *jeq_op = ops + DDS_OP_ADR_JSR (ops[3]);
  for (uint32_t i = 0; i < numcases; i++)
  {
    const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
    if (op_type_external (jeq_op[0]) || op_type_optional (jeq_op[0]))
    {
      info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
      info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
    }
    switch (valtype)
    {
      case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
      case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_16BY:
        break;
      case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
        info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
        info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
        break;
      case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
        info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
        info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
        /* fall through */
      case DDS_SOP_VAL_STU: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
      case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_BMK: {
        if (!in_recursive)
        {
          const uint32_t *target = jeq_op + DDS_OP_ADR_JSR (jeq_op[0]);
          const bool recursive = DDS_OP_ADR_JSR (jeq_op[0]) <= 0;
          const bool key_scope = top_level_key_scope && !(valtype == DDS_SOP_VAL_UNI || valtype == DDS_SOP_VAL_STU);
          const struct union_arm_visit visit = { .ops = target, .context = (union_bound_xcdrv << 2) | ((uint32_t) key_scope << 1) | (uint32_t) recursive };
          struct ddsrt_ehh *cache = union_arm_cache (&info->union_arms, numcases);
          if (cache == NULL || ddsrt_ehh_add (cache, &visit))
            dds_stream_get_ops_info1 (target, key_scope, info, false, 0, union_bound_xcdrv, recursive);
        }
        break;
      }
      case DDS_SOP_VAL_EXT:
        info->ops_valid = false; /* not allowed as a case type */
        break;
    }
    jeq_op += (DDS_OP (jeq_op[0]) == DDS_OP_JEQ) ? 3 : 4;
  }
  if (jeq_op > info->ops_end)
    info->ops_end = jeq_op;
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (ops > info->ops_end)
    info->ops_end = ops;
  return ops;
}

static void dds_stream_get_ops_info_count_mutable_member (struct dds_cdrstream_ops_info *info, uint32_t *mutable_member_count)
{
  if (*mutable_member_count == MUTABLE_MEMBER_LIMIT)
    info->mutable_member_counts_within_limit = false;
  else
    (*mutable_member_count)++;
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_get_ops_info_plc_members (const uint32_t *ops, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_xcdr1_delimited_scope, uint32_t value_bound_xcdrv, uint32_t tail_bound_xcdrv, bool in_recursive, uint32_t *mutable_member_count)
{
  uint32_t insn;
  while (info->ops_valid && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_PLM: {
        uint32_t flags = DDS_PLM_FLAGS (insn);
        const uint32_t *plm_ops = ops + DDS_OP_ADR_PLM (insn);
        if (flags & DDS_OP_FLAG_BASE)
        {
          assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
          /* Inherited members share the derived type's normalization masks. */
          (void) dds_stream_get_ops_info_plc_members (plm_ops + 1, top_level_key_scope, info, in_xcdr1_delimited_scope, value_bound_xcdrv, tail_bound_xcdrv, in_recursive, mutable_member_count);
        }
        else
        {
          dds_stream_get_ops_info_count_mutable_member (info, mutable_member_count);
          if (!in_recursive)
            dds_stream_get_ops_info1 (plm_ops, top_level_key_scope, info, in_xcdr1_delimited_scope, 0, XCDR12_REP, in_recursive);
        }
        ops += 2;
        break;
      }
      default:
        /* Only a list of (PLM, member-id) is supported. */
        info->ops_valid = false;
        return ops;
    }
  }
  if (ops > info->ops_end)
    info->ops_end = ops;
  return ops;
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_get_ops_info_plc (const uint32_t *ops, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_xcdr1_delimited_scope, uint32_t value_bound_xcdrv, uint32_t tail_bound_xcdrv, bool in_recursive)
{
  info->data_types |= DDS_DATA_TYPE_DEFAULTS_TO_XCDR2;
  if (op_is_union_adr (*ops))
  {
    if (info->toplevel_op == NULL)
      info->toplevel_op = ops;
    if ((ops[0] & DDS_OP_FLAG_KEY) && top_level_key_scope)
      info->data_types |= DDS_DATA_TYPE_CONTAINS_KEY;
    const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
    const bool at_tail = *(ops + (jmp ? jmp : 4)) == DDS_OP_RTS;
    return dds_stream_get_ops_info_uni (ops, top_level_key_scope, info, value_bound_xcdrv, tail_bound_xcdrv, at_tail, in_recursive, true);
  }

  uint32_t mutable_member_count = 0;
  return dds_stream_get_ops_info_plc_members (ops, top_level_key_scope, info, in_xcdr1_delimited_scope, value_bound_xcdrv, tail_bound_xcdrv, in_recursive, &mutable_member_count);
}

ddsrt_nonnull_all
static void dds_stream_get_ops_info1 (const uint32_t *ops, bool top_level_key_scope, struct dds_cdrstream_ops_info *info, bool in_xcdr1_delimited_scope, uint32_t value_bound_xcdrv, uint32_t tail_bound_xcdrv, bool in_recursive)
{
  uint32_t insn;
  while (info->ops_valid && (insn = *ops) != DDS_OP_RTS)
  {
    const uint32_t * const prev_ops = ops;
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        if (info->toplevel_op == NULL)
          info->toplevel_op = ops;
        if ((insn & DDS_OP_FLAG_KEY) && top_level_key_scope)
          info->data_types |= DDS_DATA_TYPE_CONTAINS_KEY;
        if (op_type_external (insn) || op_type_optional (insn))
        {
          info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
          info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
        }
        const uint32_t adr_value_bound_xcdrv = value_bound_xcdrv | (op_type_optional (insn) ? XCDR1_REP : 0u);
        if (op_type_optional (insn))
        {
          info->data_types |= DDS_DATA_TYPE_DEFAULTS_TO_XCDR2;
          in_xcdr1_delimited_scope = true;
        }
        switch (DDS_OP_TYPE (insn))
        {
          case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
            ops += 2;
            break;
          case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
            info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
            info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
            ops += 2;
            break;
          case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU:
            ops += 3;
            break;
          case DDS_SOP_VAL_BMK:
            ops += 4;
            break;
          case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
            info->descriptor_flags &= ~DDS_TOPIC_FIXED_SIZE;
            info->data_types &= ~DDS_DATA_TYPE_IS_MEMCPY_SAFE;
            ops = dds_stream_get_ops_info_seq (ops, insn, top_level_key_scope, info, in_recursive);
            break;
          case DDS_SOP_VAL_ARR:
            ops = dds_stream_get_ops_info_arr (ops, insn, top_level_key_scope, info, in_recursive);
            break;
          case DDS_SOP_VAL_UNI: {
            const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
            const bool at_tail = *(ops + (jmp ? jmp : 4)) == DDS_OP_RTS;
            ops = dds_stream_get_ops_info_uni (ops, top_level_key_scope, info, adr_value_bound_xcdrv, tail_bound_xcdrv, at_tail, in_recursive, false);
            break;
          }
          case DDS_SOP_VAL_EXT: {
            if (!op_type_optional (insn))
              in_xcdr1_delimited_scope = false;
            const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
            const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
            const uint32_t *next_ops = ops + (jmp ? jmp : 3);
            const bool at_tail = *next_ops == DDS_OP_RTS;
            const uint32_t ext_tail_bound_xcdrv = adr_value_bound_xcdrv | (at_tail ? tail_bound_xcdrv : 0u);
            bool recursive = DDS_OP_ADR_JSR (ops[2]) <= 0;
            if (!in_recursive)
              dds_stream_get_ops_info1 (jsr_ops, false, info, in_xcdr1_delimited_scope, 0, ext_tail_bound_xcdrv, recursive);
            ops = next_ops;
            break;
          }
          case DDS_SOP_VAL_STU:
            /* Op type STU is only supported as a subtype. */
            info->ops_valid = false;
            break;
        }
        break;
      }
      case DDS_SOP_JSR: {
        bool recursive = DDS_OP_JUMP (insn) <= 0;
        const bool at_tail = ops[1] == DDS_OP_RTS;
        const uint32_t jsr_tail_bound_xcdrv = at_tail ? (value_bound_xcdrv | tail_bound_xcdrv) : 0u;
        if (!in_recursive)
          dds_stream_get_ops_info1 (ops + DDS_OP_JUMP (insn), top_level_key_scope, info, in_xcdr1_delimited_scope, 0, jsr_tail_bound_xcdrv, recursive);
        ops++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID: {
        info->ops_valid = false; /* not allowed in a member list */
        break;
      }
      case DDS_SOP_DLC: {
        info->data_types |= DDS_DATA_TYPE_DEFAULTS_TO_XCDR2;
        if (!in_xcdr1_delimited_scope)
          info->supported_data_representations &= ~XCDR1_REP;
        tail_bound_xcdrv = XCDR2_REP | ((tail_bound_xcdrv | value_bound_xcdrv) & XCDR1_REP);
        value_bound_xcdrv = 0u;
        ops++;
        break;
      }
      case DDS_SOP_PLC: {
        ops = dds_stream_get_ops_info_plc (ops + 1, top_level_key_scope, info, in_xcdr1_delimited_scope, value_bound_xcdrv, tail_bound_xcdrv, in_recursive);
        break;
      }
    }
    /* An unknown opcode or type code can fall through the switches above
       without advancing. Stopping here, rather than revisiting the same
       instruction forever, also bounds the loop for static analyzers. */
    if (ops == prev_ops)
    {
      info->ops_valid = false;
      return;
    }
  }
  if (!info->ops_valid)
    return;
  ++ops; /* skip RTS op */
  if (ops > info->ops_end)
    info->ops_end = ops;
}

ddsrt_nonnull ((1, 3))
static void dds_stream_countops_keyoffset (const uint32_t *ops, uint32_t key_offset, const uint32_t **ops_end)
{
  assert (*ops_end);
  if (key_offset >= (uint32_t) (*ops_end - ops))
  {
    assert (DDS_OP (ops[key_offset]) == DDS_OP_KOF);
    *ops_end = ops + key_offset + 1 + DDS_OP_LENGTH (ops[key_offset]);
  }
}

ddsrt_nonnull_all
static void dds_stream_get_ops_info (const uint32_t *ops, struct dds_cdrstream_ops_info *info)
{
  info->toplevel_op = NULL;
  info->ops_end = ops;
  info->data_types = DDS_DATA_TYPE_IS_MEMCPY_SAFE;
  info->supported_data_representations = XCDR12_REP;
  info->descriptor_flags = DDS_TOPIC_FIXED_SIZE;
  info->mutable_member_counts_within_limit = true;
  info->ops_valid = true;
  info->union_arms = NULL;
  dds_stream_get_ops_info1 (ops, true, info, true, 0, XCDR12_REP, false);
  if (info->union_arms)
    ddsrt_ehh_free (info->union_arms);
}

#ifndef NDEBUG
static bool dds_stream_mutable_member_counts_within_limit (const uint32_t *ops)
{
  struct dds_cdrstream_ops_info info;
  dds_stream_get_ops_info (ops, &info);
  return info.mutable_member_counts_within_limit;
}
#endif

ddsrt_nonnull_all
static char *dds_stream_reuse_string_bound (dds_istream_t *is, char * restrict str, const uint32_t size)
{
  const uint32_t length = dds_is_get4 (is);
  const void *src = is->m_buffer + is->m_index;
  // Oversize bounded string is possible if try-construct is TRIM/USE_DEFAULT
  // string contents have already been patched to have terminating '\0' at the reduced length
  // I don't mind copying the extra bytes
  memcpy (str, src, length > size ? size : length);
  // Strictly speaking this is unnecessary, but it should be a rare code path and prevent a
  // buffer overrun if there's a bug in some path through normalize for bounded strings
  if (length > size)
    str[size - 1] = '\0';
  is->m_index += length;
  return str;
}

ddsrt_nonnull ((1, 3))
static char *dds_stream_reuse_string (dds_istream_t *is, char * restrict str, const struct dds_cdrstream_allocator *allocator, enum sample_data_state sample_state)
{
  const uint32_t length = dds_is_get4 (is);
  const void *src = is->m_buffer + is->m_index;
  is->m_index += length;
  if (sample_state == SAMPLE_DATA_INITIALIZED && str != NULL)
  {
    if (length == 1 && str[0] == '\0')
      return str;
    allocator->free (str);
  }
  str = allocator->malloc (length);
  memcpy (str, src, length);
  return str;
}

ddsrt_nonnull_all
static void dds_stream_default_string (char **slot, const struct dds_cdrstream_allocator *allocator, enum sample_data_state sample_state)
{
  if (sample_state == SAMPLE_DATA_KEY_DEFAULT)
  {
    *slot = NULL;
    return;
  }
  if (sample_state == SAMPLE_DATA_INITIALIZED && *slot != NULL)
  {
    if ((*slot)[0] == '\0')
      return;
    allocator->free (*slot);
  }
  *slot = allocator->malloc (sizeof (**slot));
  (*slot)[0] = '\0';
}

ddsrt_nonnull_all
static size_t wstring_utf16_nlen (const wchar_t *str, size_t maxlen)
{
  // assume sizeof(wchar_t) = uint16_t or uint32_t
  // assume uint16_t implies UTF-16 and uint32_t implies UTF-32
  // I think that should work for Unix and Windows
  DDSRT_STATIC_ASSERT (sizeof (wchar_t) == 2 || sizeof (wchar_t) == 4);
  size_t n = 0;
  for (; n < maxlen && *str != L'\0'; n++, str++)
    if ((uint32_t) *str >= 0x10000) // necessarily false if wchar_t is 16 bits
      n++;
  return n;
}

ddsrt_nonnull_all
static void wstring_from_utf16 (wchar_t * restrict dst, size_t dstlen, const uint16_t *src, size_t srclen)
{
  // src, srclen without terminating 0
  // dst, dstlen including terminating 0
  assert (dstlen > 0);
  if (sizeof (wchar_t) == 2)
  {
    // Oversize bounded string is possible if try-construct is TRIM / USE_DEFAULT
    // Terminate right after the copied characters: dst may still hold a longer
    // previous value, so terminating only at the end of the buffer is not enough
    const size_t count = srclen < dstlen - 1 ? srclen : dstlen - 1;
    memcpy (dst, src, sizeof (*src) * count);
    dst[count] = L'\0';
  }
  else
  {
    // resulting string may end up shorter than srclen because of surrogate pairs in input
    // or if try-construct is TRIM / USE_DEFAULT (for which, see above)
    uint16_t w1 = 0;
    uint32_t di = 0;
    for (uint32_t i = 0; i < srclen && di < dstlen - 1; i++)
    {
      if (src[i] < 0xd800 || src[i] >= 0xe000)
        dst[di++] = (wchar_t) src[i];
      else if (src[i] >= 0xd800 && src[i] < 0xdc00)
      {
        // should not have buffered a low surrogate, but we don't care
        w1 = src[i];
      }
      else
      {
        // high surrogate must have been seen, but ... whatever
        uint32_t u1 = ((uint32_t) (w1 - 0xd800) << 10) | (uint32_t) (src[i] - 0xdc00);
        dst[di++] = (wchar_t) (u1 + 0x10000);
        w1 = 0;
      }
    }
    dst[di] = L'\0';
  }
}

ddsrt_nonnull_all
static wchar_t *dds_stream_reuse_wstring_bound (dds_istream_t *is, wchar_t * restrict str, const uint32_t size)
{
  const uint32_t cdrsize = dds_is_get4 (is);
  const uint16_t *src = (const uint16_t *) (is->m_buffer + is->m_index);
  is->m_index += cdrsize;
  wstring_from_utf16 (str, size, src, cdrsize / 2);
  return str;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 3))
static wchar_t *dds_stream_reuse_wstring (dds_istream_t *is, wchar_t * restrict str, const struct dds_cdrstream_allocator *allocator, enum sample_data_state sample_state)
{
  const uint32_t cdrsize = dds_is_get4 (is);
  const uint16_t *src = (const uint16_t *) (is->m_buffer + is->m_index);
  is->m_index += cdrsize;
  if (sample_state == SAMPLE_DATA_INITIALIZED && str != NULL)
  {
    if (cdrsize == 0 && str[0] == L'\0')
      return str;
    allocator->free (str);
  }
  // if there are surrogates in the input and wchar_t is UTF-32, then we overallocate a bit
  str = allocator->malloc (sizeof (wchar_t) * (cdrsize / 2 + 1));
  wstring_from_utf16 (str, cdrsize / 2 + 1, src, cdrsize / 2);
  return str;
}

ddsrt_nonnull_all
static void dds_stream_default_wstring (wchar_t **slot, const struct dds_cdrstream_allocator *allocator, enum sample_data_state sample_state)
{
  if (sample_state == SAMPLE_DATA_KEY_DEFAULT)
  {
    *slot = NULL;
    return;
  }
  if (sample_state == SAMPLE_DATA_INITIALIZED && *slot != NULL)
  {
    if ((*slot)[0] == L'\0')
      return;
    allocator->free (*slot);
  }
  *slot = allocator->malloc (sizeof (**slot));
  (*slot)[0] = L'\0';
}

ddsrt_nonnull_all
static void dds_stream_skip_forward (dds_istream_t *is, uint32_t len, const uint32_t elem_size)
{
  if (elem_size && len)
    is->m_index += len * elem_size;
}

ddsrt_nonnull_all
static void dds_stream_skip_string (dds_istream_t *is)
{
  const uint32_t length = dds_is_get4 (is);
  dds_stream_skip_forward (is, length, 1);
}

ddsrt_nonnull_all
static void dds_stream_skip_wstring (dds_istream_t *is)
{
  const uint32_t length = dds_is_get4 (is);
  dds_stream_skip_forward (is, length, 1);
}

/* Standalone idlc descriptors contain the immutable program and key offsets.
   A key operation borrows those and prepares its derived metadata once. */
static bool prepare_standalone_keys (struct dds_cdrstream_desc *tmp, const struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator);
static void fini_standalone_keys (struct dds_cdrstream_desc *tmp, const struct dds_cdrstream_allocator *allocator);

#ifndef NDEBUG
static bool key_optimized_allowed (uint32_t insn)
{
  return (DDS_OP (insn) == DDS_OP_ADR && (insn & DDS_OP_FLAG_KEY) &&
  (!type_has_subtype_or_members (DDS_OP_TYPE (insn)) // don't allow seq, uni, arr (unless exception below), struct (unless exception below)
    || (DDS_OP_TYPE (insn) == DDS_SOP_VAL_ARR && (is_primitive_or_enum_or_bitmask_type (DDS_OP_SUBTYPE (insn)))) // allow prim-array, enum-array and bitmask-array as key
    || DDS_OP_TYPE (insn) == DDS_SOP_VAL_EXT // allow fields in nested structs as key
  ));
}
#endif

ddsrt_attribute_warn_unused_result
static enum tryconstruct tryconstruct_mode (const uint32_t insn, const bool for_subtype)
{
  if (!for_subtype)
  {
    switch (insn & (DDS_OP_FLAG_TYPE_TC_DEF | DDS_OP_FLAG_TYPE_TC_TRIM))
    {
      case 0: return TC_DISCARD;
      case DDS_OP_FLAG_TYPE_TC_TRIM: return TC_TRIM;
      case DDS_OP_FLAG_TYPE_TC_DEF: return TC_USE_DEFAULT;
      //case DDS_OP_FLAG_TYPE_TC_DEF | DDS_OP_FLAG_TYPE_TC_TRIM: fall-through
    }
  }
  else
  {
    switch (insn & (DDS_OP_FLAG_SUBTYPE_TC_DEF | DDS_OP_FLAG_SUBTYPE_TC_TRIM))
    {
      case 0: return TC_DISCARD;
      case DDS_OP_FLAG_SUBTYPE_TC_TRIM: return TC_TRIM;
      case DDS_OP_FLAG_SUBTYPE_TC_DEF: return TC_USE_DEFAULT;
      //case DDS_OP_FLAG_SUBTYPE_TC_DEF | DDS_OP_FLAG_SUBTYPE_TC_TRIM: fall-through
    }
  }
  return TC_REJECT;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static uint64_t read_varsized_as_uint64 (dds_istream_t *is, uint32_t insn)
{
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1: return dds_is_get1 (is);
    case 2: return dds_is_get2 (is);
    case 4: return dds_is_get4 (is);
    case 8: return dds_is_get8 (is);
  }
  assert (0);
  return 0;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static uint64_t read_union_discriminant (dds_istream_t *is, uint32_t insn)
{
  enum dds_stream_typecode type = DDS_OP_SUBTYPE (insn);
  assert (is_primitive_or_enum_or_bitmask_type (type));
  switch (type)
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY:
      return dds_is_get1 (is);
    case DDS_SOP_VAL_2BY:
    case DDS_SOP_VAL_WCHAR:
      return dds_is_get2 (is);
    case DDS_SOP_VAL_4BY:
      return dds_is_get4 (is);
    case DDS_SOP_VAL_8BY:
      return dds_is_get8 (is);
    case DDS_SOP_VAL_ENU:
    case DDS_SOP_VAL_BMK:
      return read_varsized_as_uint64 (is, insn);
    default:
      break;
  }
  abort ();
  return 0;
}

static uint32_t get_union_discriminant_size (uint32_t insn)
{
  enum dds_stream_typecode type = DDS_OP_SUBTYPE (insn);
  assert (is_primitive_or_enum_or_bitmask_type (type));
  switch (type)
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY:
    case DDS_SOP_VAL_2BY:
    case DDS_SOP_VAL_4BY:
    case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_WCHAR:
      return get_primitive_size (type);
    case DDS_SOP_VAL_ENU:
    case DDS_SOP_VAL_BMK:
      return DDS_OP_TYPE_SZ (insn);
    default:
      break;
  }
  abort ();
  return 0;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *find_union_case (const uint32_t *union_ops, uint64_t disc)
{
  assert (DDS_OP_TYPE (*union_ops) == DDS_SOP_VAL_UNI);
  const bool has_default = *union_ops & DDS_OP_FLAG_DEF;
  const uint32_t numcases = union_ops[2];
  const uint32_t *jeq_op = union_ops + DDS_OP_ADR_JSR (union_ops[3]);
  /* Find union case; default case is always the last one */
  assert (numcases > 0);
  uint32_t ci;
#ifndef NDEBUG
  size_t idx = 0;
  for (ci = 0; ci < numcases; ci++)
  {
    if (DDS_OP (jeq_op[idx]) == DDS_OP_JEQ)
      idx += 3;
    else
    {
      assert (DDS_OP (jeq_op[idx]) == DDS_OP_JEQ4);
      idx += 4;
    }
  }
#endif
  for (ci = 0; ci < numcases - (has_default ? 1 : 0); ci++)
  {
    if (jeq_op[1] == disc)
      return jeq_op;
    jeq_op += (DDS_OP (jeq_op[0]) == DDS_OP_JEQ) ? 3 : 4;
  }
  return (ci < numcases) ? jeq_op : NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *skip_sequence_insns (const uint32_t *ops)
{
  const uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (*ops)) ? 1 : 0;
  switch (DDS_OP_SUBTYPE (*ops))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return ops + 2 + bound_op;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU:
      return ops + 3 + bound_op;
    case DDS_SOP_VAL_BMK:
      return ops + 4 + bound_op;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
      return ops + (jmp ? jmp : 4 + bound_op); /* FIXME: why would jmp be 0? */
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not allowed */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *skip_array_insns (const uint32_t *ops)
{
  assert (DDS_OP_TYPE (*ops) == DDS_SOP_VAL_ARR);
  switch (DDS_OP_SUBTYPE (*ops))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return ops + 3;
    case DDS_SOP_VAL_ENU:
      return ops + 4;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_BMK:
      return ops + 5;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      return ops + (jmp ? jmp : 5);
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *skip_array_insns_default (uint32_t insn, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  const uint32_t num = ops[2];
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: {
      /* Default native storage, whose wchar_t width can differ from CDR. */
      const uint32_t elem_size = get_collection_elem_size (insn, ops);
      memset (data, 0, num * elem_size);
      return ops + 3;
    }
    case DDS_SOP_VAL_ENU: {
      const uint32_t default_value = dds_stream_enum_default_value (mid_table, ops, ops[3]);
      uint32_t *xs = (uint32_t *) data;
      if (default_value == 0)
        memset (xs, 0, num * sizeof (*xs));
      else
        for (uint32_t i = 0; i < num; i++)
          xs[i] = default_value;
      return ops + 4;
    }
    case DDS_SOP_VAL_BMK: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      memset (data, 0, num * elem_size);
      return ops + 5;
    }
    case DDS_SOP_VAL_STR: {
      char **ptr = (char **) data;
      for (uint32_t i = 0; i < num; i++)
        dds_stream_default_string (&ptr[i], allocator, sample_state);
      return ops + 3;
    }
    case DDS_SOP_VAL_WSTR: {
      wchar_t **ptr = (wchar_t **) data;
      for (uint32_t i = 0; i < num; i++)
        dds_stream_default_wstring (&ptr[i], allocator, sample_state);
      return ops + 3;
    }
    case DDS_SOP_VAL_BST: {
      char *ptr = (char *) data;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (ptr + i * elem_size)[0] = '\0';
      return ops + 5;
    }
    case DDS_SOP_VAL_BWSTR: {
      wchar_t *ptr = (wchar_t *) data;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (ptr + i * elem_size)[0] = L'\0';
      return ops + 5;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (void) dds_stream_skip_insns_default (data + i * elem_size, allocator, mid_table, jsr_ops, sample_state);
      return ops + (jmp ? jmp : 5);
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

static uint64_t load_union_discriminant (const char *discaddr, uint32_t insn)
{
  switch (DDS_OP_SUBTYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: return *((const uint8_t *) discaddr);
    case DDS_SOP_VAL_2BY: return *((const uint16_t *) discaddr);
    case DDS_SOP_VAL_4BY: return *((const uint32_t *) discaddr);
    case DDS_SOP_VAL_8BY: return *((const uint64_t *) discaddr);
    case DDS_SOP_VAL_WCHAR: return (uint64_t) *((const wchar_t *) discaddr);
    case DDS_SOP_VAL_ENU: return dds_stream_enum_value_image (&insn, *((const uint32_t *) discaddr));
    case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: return *((const uint8_t *) discaddr);
        case 2: return *((const uint16_t *) discaddr);
        case 4: return *((const uint32_t *) discaddr);
        default: /* case 8: */ return *((const uint64_t *) discaddr);
      }
    default: abort ();
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline uint32_t const * stream_union_switch_case (uint32_t insn, uint64_t disc, char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum sample_data_state *sample_state)
{
  /* Switching union cases causes big trouble if some cases have sequences or strings,
     and other cases have other things mapped to those addresses.  So, pretend to be
     nice by freeing whatever was allocated, and set the sample data state to UNINITIALIZED.
     This will make any preallocated buffers go to waste, but it does allow reusing the message
     from read-to-read, at the somewhat reasonable price of a slower deserialization. */
  if (*sample_state == SAMPLE_DATA_INITIALIZED)
  {
    dds_stream_free_sample_uni (discaddr, baseaddr, allocator, ops, insn, CDR_KIND_DATA);
    *sample_state = SAMPLE_DATA_UNINITIALIZED;
  }

  switch (DDS_OP_SUBTYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY:
      *((uint8_t *) discaddr) = (uint8_t) disc;
      break;
    case DDS_SOP_VAL_2BY:
      *((uint16_t *) discaddr) = (uint16_t) disc;
      break;
    case DDS_SOP_VAL_WCHAR:
      *((wchar_t *) discaddr) = (wchar_t) disc;
      break;
    case DDS_SOP_VAL_4BY:
      *((uint32_t *) discaddr) = (uint32_t) disc;
      break;
    case DDS_SOP_VAL_ENU:
      *((uint32_t *) discaddr) = dds_stream_enum_value_from_image (&insn, (uint32_t) disc);
      break;
    case DDS_SOP_VAL_8BY:
      *((uint64_t *) discaddr) = (uint64_t) disc;
      break;
    case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *((uint8_t *) discaddr) = (uint8_t) disc; break;
        case 2: *((uint16_t *) discaddr) = (uint16_t) disc; break;
        case 4: *((uint32_t *) discaddr) = (uint32_t) disc; break;
        default: /* case 8: */ *((uint64_t *) discaddr) = disc; break;
      }
      break;
    default:
      break;
  }

  return find_union_case (ops, disc);
}

ddsrt_nonnull_all
static void dds_stream_union_member_alloc_external (uint32_t const * const jeq_op, const enum dds_stream_typecode valtype, void ** valaddr, const struct dds_cdrstream_allocator *allocator, enum sample_data_state *sample_state)
{
  assert (DDS_OP (jeq_op[0]) == DDS_OP_JEQ4);
  if (*sample_state != SAMPLE_DATA_INITIALIZED || *((char **) *valaddr) == NULL)
  {
    uint32_t sz = get_jeq4_type_size (valtype, jeq_op);
    *((char **) *valaddr) = allocator->malloc (sz);
    *sample_state = SAMPLE_DATA_UNINITIALIZED;
  }
  *valaddr = *((char **) *valaddr);
}

static void dds_stream_default_union_case (char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, uint32_t const * const jeq_op, enum sample_data_state sample_state)
{
  const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
  void *valaddr = baseaddr + jeq_op[2];

  if (op_type_external (jeq_op[0]))
  {
    if (sample_state == SAMPLE_DATA_KEY_DEFAULT)
    {
      *(void **) valaddr = NULL;
      return;
    }
    dds_stream_union_member_alloc_external (jeq_op, valtype, &valaddr, allocator, &sample_state);
  }

  switch (valtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: *((uint8_t *) valaddr) = 0; break;
    case DDS_SOP_VAL_2BY: *((uint16_t *) valaddr) = 0; break;
    case DDS_SOP_VAL_4BY: *((uint32_t *) valaddr) = 0; break;
    case DDS_SOP_VAL_ENU: *((uint32_t *) valaddr) = dds_stream_enum_default_value (mid_table, jeq_op, jeq_op[3]); break;
    case DDS_SOP_VAL_8BY: *((uint64_t *) valaddr) = 0; break;
    case DDS_SOP_VAL_16BY: memset (valaddr, 0, 16); break;
    case DDS_SOP_VAL_STR: dds_stream_default_string (valaddr, allocator, sample_state); break;
    case DDS_SOP_VAL_WSTR: dds_stream_default_wstring (valaddr, allocator, sample_state); break;
    case DDS_SOP_VAL_WCHAR: *((wchar_t *) valaddr) = L'\0'; break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_BMK:
      (void) dds_stream_skip_insns_default (valaddr, allocator, mid_table, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), sample_state);
      break;
    case DDS_SOP_VAL_EXT:
      abort (); /* not supported */
      break;
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static uint64_t union_default_discriminant (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, const uint32_t insn)
{
  if (DDS_OP_SUBTYPE (insn) == DDS_SOP_VAL_ENU)
    return dds_stream_enum_value_image (ops, dds_stream_enum_default_value (mid_table, ops, ops[4]));
  return 0;
}

static const uint32_t * skip_union_insns_default (uint32_t insn, char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  const uint64_t disc = union_default_discriminant (mid_table, ops, insn);
  uint32_t const * const jeq_op = stream_union_switch_case (insn, disc, discaddr, baseaddr, allocator, ops, &sample_state);
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (jeq_op)
    dds_stream_default_union_case (baseaddr, allocator, mid_table, jeq_op, sample_state);
  return ops;
}

static uint32_t get_length_code_seq (const enum dds_stream_typecode subtype)
{
  switch (subtype)
  {
    /* Sequence length can be used as byte length */
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY:
      return LENGTH_CODE_ALSO_NEXTINT;

    /* A sequence with primitive subtype does not include a DHEADER,
       only the seq length, so we have to include a NEXTINT */
    case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return LENGTH_CODE_NEXTINT;

    /* Sequence length (item count) is used to calculate byte length */
    case DDS_SOP_VAL_4BY:
      return LENGTH_CODE_ALSO_NEXTINT4;
    case DDS_SOP_VAL_8BY:
      return LENGTH_CODE_ALSO_NEXTINT8;

    /* Sequences with non-primitive subtype contain a DHEADER */
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU:
      return LENGTH_CODE_ALSO_NEXTINT;

    /* not supported */
    case DDS_SOP_VAL_EXT:
      abort ();
      break;
  }
  abort ();
  return 0u;
}

static uint32_t get_length_code_arr (const enum dds_stream_typecode subtype)
{
  switch (subtype)
  {
    /* An array with primitive subtype does not include a DHEADER,
       so we have to include a NEXTINT */
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return LENGTH_CODE_NEXTINT;

    /* Arrays with non-primitive subtype contain a DHEADER */
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU:
      return LENGTH_CODE_ALSO_NEXTINT;

    /* not supported */
    case DDS_SOP_VAL_EXT:
      abort ();
      break;
  }
  abort ();
  return 0u;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static uint32_t get_length_code (const uint32_t *ops)
{
  ops = plc_unwrap_union_member (ops);
  const uint32_t insn = *ops;
  assert (insn != DDS_OP_RTS);
  switch (DDS_OP (insn))
  {
    case DDS_SOP_ADR: {
      switch (DDS_OP_TYPE (insn))
      {
        case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: return LENGTH_CODE_1B;
        case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_WCHAR: return LENGTH_CODE_2B;
        case DDS_SOP_VAL_4BY: return LENGTH_CODE_4B;
        case DDS_SOP_VAL_8BY: return LENGTH_CODE_8B;
        case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
          switch (DDS_OP_TYPE_SZ (insn))
          {
            case 1: return LENGTH_CODE_1B;
            case 2: return LENGTH_CODE_2B;
            case 4: return LENGTH_CODE_4B;
            case 8: return LENGTH_CODE_8B;
          }
          break;
        case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
          return LENGTH_CODE_ALSO_NEXTINT; /* nextint overlaps with length from serialized string data */
        case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: return get_length_code_seq (DDS_OP_SUBTYPE (insn));
        case DDS_SOP_VAL_ARR: return get_length_code_arr (DDS_OP_SUBTYPE (insn));
        case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_EXT: case DDS_SOP_VAL_16BY:
          return LENGTH_CODE_NEXTINT; /* FIXME: may be optimized for specific cases, e.g. when EXT type is appendable */
        case DDS_SOP_VAL_STU: abort (); break; /* op type STU only supported as subtype */
      }
      break;
    }
    case DDS_SOP_JSR:
      return get_length_code (ops + DDS_OP_JUMP (insn));
    case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
      abort ();
      break;
    case DDS_SOP_DLC: case DDS_SOP_PLC:
      /* members of (final/appendable/mutable) aggregated types are included using ADR | EXT */
      abort();
      break;
  }
  return 0;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool is_member_present (const char *data, const uint32_t *ops)
{
  ops = plc_unwrap_union_member (ops);
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        if (op_type_optional (insn))
        {
          const void *addr = data + ops[1];
          addr = *(char **) addr; /* de-reference also for type STR */
          return addr != NULL;
        }
        /* assume non-optional members always present */
        return true;
      }
      case DDS_SOP_JSR:
        return is_member_present (data, ops + DDS_OP_JUMP (insn));
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_MID:
      case DDS_SOP_DLC: case DDS_SOP_PLC: case DDS_SOP_PLM:
        abort ();
        break;
    }
  }
  abort ();
  return false;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool find_member_id (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *adr_op, uint32_t *mid)
{
  if (mid_table->table == NULL)
    return false;
  struct dds_cdrstream_desc_mid tmpl = { .adr_offs = (uint32_t) (adr_op - mid_table->op0) };
  const struct dds_cdrstream_desc_mid *m = ddsrt_hh_lookup (mid_table->table, &tmpl);
  if (m != NULL && m->mid != UINT32_MAX)
    *mid = m->mid;
  return m != NULL && m->mid != UINT32_MAX;
}

/* A struct selected by a union arm has no unconditional path in the topic's
   sorted KOF list. Keep its projected members in ID order for the canonical
   KeyHash representation. Sample CDR continues to use the original program. */
struct keyholder_member {
  const uint32_t *op;
  uint32_t base_offset;
  uint32_t id;
};

struct dds_cdrstream_keyholder_layout {
  const uint32_t *end;
  uint32_t n;
  struct keyholder_member members[];
};

static inline const struct dds_cdrstream_keyholder_layout *keyholder_layout (
    const struct dds_cdrstream_desc_mid_table *table, const uint32_t *ops)
{
  if (!table->has_keyholder_layouts)
    return NULL;
  struct dds_cdrstream_desc_mid key = { .adr_offs = (uint32_t) (ops - table->op0) };
  const struct dds_cdrstream_desc_mid *m = ddsrt_hh_lookup (table->table, &key);
  return m ? m->keyholder : NULL;
}

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN
ddsrt_nonnull_all
static inline void dds_stream_to_BE_insitu (void *vbuf, uint32_t size, uint32_t num)
{
  dds_stream_swap_impl (vbuf, size, num);
}
ddsrt_nonnull_all
static inline void dds_stream_to_LE_insitu (void *vbuf, uint32_t size, uint32_t num)
{
  (void) vbuf;
  (void) size;
  (void) num;
}
#define dds_stream_to__insitu dds_stream_to_LE_insitu
#else /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */
ddsrt_nonnull_all
static inline void dds_stream_to_BE_insitu (void *vbuf, uint32_t size, uint32_t num)
{
  (void) vbuf;
  (void) size;
  (void) num;
}
ddsrt_nonnull_all
static inline void dds_stream_to_LE_insitu (void *vbuf, uint32_t size, uint32_t num)
{
  dds_stream_swap_impl (vbuf, size, num);
}
#define dds_stream_to__insitu dds_stream_to_BE_insitu
#endif /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */

static void write_error (void) { }
static const uint32_t *write_error_ops (void) { write_error (); return NULL; }
static bool write_error_bool (void) { write_error (); return false; }

struct write_mutable_union_disc_arg {
  const struct dds_cdrstream_desc_mid_table *mid_table;
  const uint32_t *ops;
  uint32_t insn;
  const void *discaddr;
  uint64_t *disc;
};

struct write_mutable_union_case_arg {
  const struct dds_cdrstream_desc_mid_table *mid_table;
  const char *baseaddr;
  const uint32_t *jeq_op;
  enum cdr_data_kind cdr_kind;
};

// Little-endian
#define NAME_BYTE_ORDER_EXT LE
#include "dds_cdrstream_write.part.h"
#undef NAME_BYTE_ORDER_EXT

// Big-endian
#define NAME_BYTE_ORDER_EXT BE
#include "dds_cdrstream_write.part.h"
#undef NAME_BYTE_ORDER_EXT

// Native-endian
#define NAME_BYTE_ORDER_EXT
#include "dds_cdrstream_write.part.h"
#undef NAME_BYTE_ORDER_EXT

#ifndef NDEBUG
#define STREAM_SIZE_CHECK_INIT(str) const size_t check_start_index = (str).m_index
#define STREAM_SIZE_CHECK(str) do { \
    const size_t check_size = dds_stream_getsize_sample (data, desc, (str).m_xcdr_version); \
    assert (!res || check_size == (str).m_index - check_start_index); \
  } while (0)
#else
#define STREAM_SIZE_CHECK_INIT(str) do {} while (0)
#define STREAM_SIZE_CHECK(str) do {} while (0)
#endif

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN

bool dds_stream_write_sample (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (*os);
  const bool res = dds_stream_write_sampleLE ((dds_ostreamLE_t *) os, allocator, data, desc);
  STREAM_SIZE_CHECK (*os);
  return res;
}

bool dds_stream_write_sampleLE (dds_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (os->x);
  const size_t opt_size = os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 ? desc->opt_size_xcdr1 : desc->opt_size_xcdr2;
  bool res;
  if (opt_size && desc->align && (os->x.m_index % desc->align) == 0) {
    restrict_ostream_t ros;
    memcpy (&ros, os, sizeof (*os));
    ros.x.m_align_off = 0;
    dds_os_put_bytes_base (&ros.x, allocator, data, (uint32_t) opt_size);
    memcpy (os, &ros, sizeof (*os));
    res = true;
  } else {
    res = dds_stream_write_with_midLE (os, allocator, &desc->member_ids, data, desc->ops.ops) != NULL;
  }
  STREAM_SIZE_CHECK (os->x);
  return res;
}

bool dds_stream_write_sampleBE (dds_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (os->x);
  const bool res = (dds_stream_write_with_midBE (os, allocator, &desc->member_ids, data, desc->ops.ops) != NULL);
  STREAM_SIZE_CHECK (os->x);
  return res;
}

#else /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */

bool dds_stream_write_sample (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (*os);
  const bool res = dds_stream_write_sampleBE ((dds_ostreamBE_t *) os, allocator, data, desc);
  STREAM_SIZE_CHECK (*os);
  return res;
}

bool dds_stream_write_sampleLE (dds_ostreamLE_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (os->x);
  const bool res = (dds_stream_write_with_midLE (os, allocator, &desc->member_ids, data, desc->ops.ops) != NULL);
  STREAM_SIZE_CHECK (os->x);
  return res;
}

bool dds_stream_write_sampleBE (dds_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const void *data, const struct dds_cdrstream_desc *desc)
{
  STREAM_SIZE_CHECK_INIT (os->x);
  const size_t opt_size = os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 ? desc->opt_size_xcdr1 : desc->opt_size_xcdr2;
  bool res;
  if (opt_size && desc->align && (os->x.m_index % desc->align) == 0) {
    restrict_ostream_t ros;
    memcpy (&ros, os, sizeof (*os));
    ros.x.m_align_off = 0;
    dds_os_put_bytes_base (&ros.x, allocator, data, (uint32_t) opt_size);
    memcpy (os, &ros, sizeof (*os));
    res = true;
  } else {
    res = dds_stream_write_with_midBE (os, allocator, &desc->member_ids, data, desc->ops.ops) != NULL;
  }
  STREAM_SIZE_CHECK (os->x);
  return res;
}

#endif /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */

#undef STREAM_SIZE_CHECK
#undef STREAM_SIZE_CHECK_INIT

const uint32_t * dds_stream_write_with_byte_order (dds_ostream_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum ddsrt_byte_order_selector bo)
{
  if (bo == DDSRT_BOSEL_LE)
    return dds_stream_write_with_midLE ((dds_ostreamLE_t *) os, allocator, mid_table, data, ops);
  else if (bo == DDSRT_BOSEL_BE)
    return dds_stream_write_with_midBE ((dds_ostreamBE_t *) os, allocator, mid_table, data, ops);
  else
    return dds_stream_write_with_mid (os, allocator, mid_table, data, ops);
}

struct getsize_state {
  size_t pos;
  size_t align_off; // for XCDR1 mutable encoding
  const size_t alignmask; // max align (= 4 or 8 depending on XCDR version) - 1 => 3 or 7
  const enum cdr_data_kind cdr_kind;
  const enum dds_cdr_enc_version xcdr_version;
};

ddsrt_nonnull_all
static const uint32_t *dds_stream_getsize_impl (struct getsize_state *st, const char *data, const uint32_t *ops, enum cdr_member_scope scope);

ddsrt_nonnull_all
static inline void getsize_reserve (struct getsize_state *st, uint32_t elemsz)
{
  // elemsz is also alignment
  assert (elemsz == 1 || elemsz == 2 || elemsz == 4 || elemsz == 8 || elemsz == 16);
  assert (st->alignmask == 3 || st->alignmask == 7);
  const size_t a = (elemsz - 1) & st->alignmask;
  const size_t pad = ((a + 1) - ((st->pos - st->align_off) & a)) % (a + 1);
  st->pos += pad + elemsz;
}

ddsrt_nonnull_all
static inline void getsize_reserve_many (struct getsize_state *st, uint32_t elemsz, uint32_t n)
{
  // elemsz is also alignment
  if (n == 0)
    return;
  getsize_reserve (st, elemsz);
  st->pos += (n - 1) * elemsz;
}

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_bstring (struct getsize_state *st, const char *val, uint32_t bound)
{
  // if for some reason the bound was 0 in the instruction (which it shouldn't be because it
  // includes the terminating 0), it wraps around on subtracting 1 to account for the terminator
  // end we end up here with UINT32_MAX.
  assert (bound < UINT32_MAX);
  const size_t length = strnlen (val, bound + 1);
  if (length > bound)
    return false;
  const uint32_t size = (uint32_t) length + 1; // string includes '\0'
  getsize_reserve (st, 4);
  getsize_reserve_many (st, 1, size);
  return true;
}

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_bwstring (struct getsize_state *st, const wchar_t *val, uint32_t bound)
{
  // if for some reason the bound was 0 in the instruction (which it shouldn't be because it
  // includes the terminating 0), it wraps around on subtracting 1 to account for the terminator
  // end we end up here with UINT32_MAX.
  assert (bound < UINT32_MAX);
  const size_t length = wstring_utf16_nlen (val, bound + 1);
  if (length > bound)
    return false;
  uint32_t size = (uint32_t) length; // wstring does not include a terminator
  getsize_reserve (st, 4);
  getsize_reserve_many (st, 2, size);
  return true;
}

ddsrt_nonnull ((1)) ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_string (struct getsize_state *st, const char *val)
{
  if (val) {
    return dds_stream_getsize_bstring (st, val, UINT32_MAX - 1);
  } else {
    getsize_reserve (st, 4);
    getsize_reserve_many (st, 1, 1);
    return true;
  }
}

ddsrt_nonnull ((1)) ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_wstring (struct getsize_state *st, const wchar_t *val)
{
  if (val) {
    return dds_stream_getsize_bwstring (st, val, UINT32_MAX - 1);
  } else {
    getsize_reserve (st, 4);
    return true;
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_getsize_seq (struct getsize_state *st, const char *addr, const uint32_t *ops, uint32_t insn)
{
  const dds_sequence_t * const seq = (const dds_sequence_t *) addr;
  uint32_t xcdrv = st->xcdr_version;

  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  uint32_t bound = bound_op ? ops[2] : 0;

  if (is_dheader_needed (subtype, xcdrv))
  {
    /* getsize_reserve space for DHEADER */
    getsize_reserve (st, 4);
  }

  const uint32_t num = seq->_length;
  if (bound && num > bound)
    return NULL;
  if (num > 0 && seq->_buffer == NULL)
    return NULL;

  getsize_reserve (st, 4);
  if (num == 0)
  {
    ops = skip_sequence_insns (ops);
  }
  else
  {
    /* following length, stream is aligned to mod 4 */
    switch (subtype)
    {
      case DDS_SOP_VAL_BLN:
        getsize_reserve_many (st, 1, num);
        ops += 2 + bound_op;
        break;
      case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
        getsize_reserve_many (st, get_primitive_size (subtype), num);
        ops += 2 + bound_op;
        break;
      case DDS_SOP_VAL_ENU:
        getsize_reserve_many (st, DDS_OP_TYPE_SZ (insn), num);
        ops += 3 + bound_op;
        break;
      case DDS_SOP_VAL_BMK:
        getsize_reserve_many (st, DDS_OP_TYPE_SZ (insn), num);
        ops += 4 + bound_op;
        break;
      case DDS_SOP_VAL_STR: {
        const char **ptr = (const char **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_getsize_string (st, ptr[i]))
            return NULL;
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_WSTR: {
        const wchar_t **ptr = (const wchar_t **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_getsize_wstring (st, ptr[i]))
            return NULL;
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_BST: {
        const char *ptr = (const char *) seq->_buffer;
        const uint32_t elem_size = ops[2 + bound_op];
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_getsize_bstring (st, ptr + i * elem_size, elem_size - 1))
            return NULL;
        ops += 3 + bound_op;
        break;
      }
      case DDS_SOP_VAL_BWSTR: {
        const wchar_t *ptr = (const wchar_t *) seq->_buffer;
        const uint32_t elem_size = ops[2 + bound_op];
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_getsize_bwstring (st, ptr + i * elem_size, elem_size - 1))
            return NULL;
        ops += 3 + bound_op;
        break;
      }
      case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
        const uint32_t elem_size = ops[2 + bound_op];
        const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
        uint32_t const * const jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
        ops += (jmp ? jmp : (4 + bound_op)); /* FIXME: why would jmp be 0? */
        /* An empty final struct has no members or wire header. */
        if (*jsr_ops == DDS_OP_RTS)
          break;
        const char *ptr = (const char *) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_getsize_impl (st, ptr + i * elem_size, jsr_ops, key_scope_for_type (subtype)))
            return NULL;
        break;
      }
      case DDS_SOP_VAL_EXT:
        abort (); /* op type EXT as sequence subtype not supported */
        return NULL;
    }
  }

  return ops;
}

static const uint32_t *dds_stream_getsize_arr (struct getsize_state *st, const char *addr, const uint32_t *ops, uint32_t insn)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t xcdrv = st->xcdr_version;
  if (is_dheader_needed (subtype, xcdrv))
  {
    /* getsize_reserve space for DHEADER */
    getsize_reserve (st, 4);
  }
  const uint32_t num = ops[2];
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN:
      getsize_reserve_many (st, 1, num);
      ops += 3;
      break;
    case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      getsize_reserve_many (st, get_primitive_size (subtype), num);
      ops += 3;
      break;
    case DDS_SOP_VAL_ENU:
      getsize_reserve_many (st, DDS_OP_TYPE_SZ (insn), num);
      ops += 4;
      break;
    case DDS_SOP_VAL_BMK:
      getsize_reserve_many (st, DDS_OP_TYPE_SZ (insn), num);
      ops += 5;
      break;
    case DDS_SOP_VAL_STR: {
      const char **ptr = (const char **) addr;
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_getsize_string (st, ptr[i]))
          return NULL;
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_WSTR: {
      const wchar_t **ptr = (const wchar_t **) addr;
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_getsize_wstring (st, ptr[i]))
          return NULL;
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_BST: {
      const char *ptr = (const char *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_getsize_bstring (st, ptr + i * elem_size, elem_size - 1))
          return NULL;
      ops += 5;
      break;
    }
    case DDS_SOP_VAL_BWSTR: {
      const wchar_t *ptr = (const wchar_t *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_getsize_bwstring (st, ptr + i * elem_size, elem_size - 1))
          return NULL;
      ops += 5;
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t * jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_getsize_impl (st, addr + i * elem_size, jsr_ops, key_scope_for_type (subtype)))
          return NULL;
      ops += (jmp ? jmp : 5);
      break;
    }
    case DDS_SOP_VAL_EXT:
      abort (); /* op type EXT as array subtype not supported */
      break;
  }

  return ops;
}

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_union_discriminant (struct getsize_state *st, uint32_t insn, const void *addr, uint64_t *disc)
{
  enum dds_stream_typecode type = DDS_OP_SUBTYPE (insn);
  assert (is_primitive_or_enum_or_bitmask_type (type));
  switch (type)
  {
    case DDS_SOP_VAL_BLN:
      *disc = *((const uint8_t *) addr) != 0;
      getsize_reserve (st, 1);
      break;
    case DDS_SOP_VAL_1BY:
      *disc = *((const uint8_t *) addr);
      getsize_reserve (st, 1);
      break;
    case DDS_SOP_VAL_2BY:
      *disc = *((const uint16_t *) addr);
      getsize_reserve (st, 2);
      break;
    case DDS_SOP_VAL_WCHAR:
      *disc = (uint64_t) *((const wchar_t *) addr);
      getsize_reserve (st, 2);
      break;
    case DDS_SOP_VAL_4BY:
      *disc = *((const uint32_t *) addr);
      getsize_reserve (st, 4);
      break;
    case DDS_SOP_VAL_8BY:
      *disc = *((const uint64_t *) addr);
      getsize_reserve (st, 8);
      break;
    case DDS_SOP_VAL_ENU: {
      uint32_t image = 0;
      if (!dds_stream_enum_value_image_from_memory (&insn, *((const uint32_t *) addr), &image))
        return false;
      *disc = image;
      getsize_reserve (st, DDS_OP_TYPE_SZ (insn));
      break;
    }
    case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *disc = *((const uint8_t *) addr); break;
        case 2: *disc = *((const uint16_t *) addr); break;
        case 4: *disc = *((const uint32_t *) addr); break;
        default: /* case 8: */ *disc = *((const uint64_t *) addr); break;
      }
      getsize_reserve (st, DDS_OP_TYPE_SZ (insn));
      break;
    default:
      abort ();
  }
  return true;
}

ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_union_case_value (struct getsize_state *st, const char *baseaddr, const uint32_t *jeq_op)
{
  const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
  const void *valaddr = baseaddr + jeq_op[2];

  /* Union members cannot be optional, only external. For string types, the pointer
     is dereferenced below (and there is no extra pointer indirection when using
     @external for STR types) */
  if (op_type_external (jeq_op[0]) && valtype != DDS_SOP_VAL_STR && valtype != DDS_SOP_VAL_WSTR)
  {
    assert (DDS_OP (jeq_op[0]) == DDS_OP_JEQ4);
    valaddr = *(char **) valaddr;
    if (!valaddr)
      return false;
  }

  switch (valtype)
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: getsize_reserve (st, 1); break;
    case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_2BY: getsize_reserve (st, 2); break;
    case DDS_SOP_VAL_4BY: getsize_reserve (st, 4); break;
    case DDS_SOP_VAL_8BY: getsize_reserve (st, 8); break;
    case DDS_SOP_VAL_16BY: getsize_reserve (st, 16); break;
    case DDS_SOP_VAL_ENU: getsize_reserve (st, DDS_OP_TYPE_SZ (jeq_op[0])); break;
    case DDS_SOP_VAL_STR:
      if (!dds_stream_getsize_string (st, *(const char **) valaddr))
        return false;
      break;
    case DDS_SOP_VAL_WSTR:
      if (!dds_stream_getsize_wstring (st, *(const wchar_t **) valaddr))
        return false;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_BMK:
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
      if (!dds_stream_getsize_impl (st, valaddr, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), key_scope_for_type (valtype)))
        return false;
      break;
    case DDS_SOP_VAL_EXT:
      abort (); /* op type EXT as union subtype not supported */
      break;
  }
  return true;
}

static bool dds_stream_getsize_xcdr1_mutable_union_member_begin (struct getsize_state *st)
{
  bool alignment_offset_by_4 = false;
  getsize_reserve_many (st, 4, 3);
  if (((st->pos - st->align_off) % 8) != 0)
  {
    st->align_off += 4;
    alignment_offset_by_4 = true;
  }
  return alignment_offset_by_4;
}

static const uint32_t *dds_stream_getsize_mutable_uni (struct getsize_state *st, const char *discaddr, const char *baseaddr, const uint32_t *ops, uint32_t insn)
{
  uint64_t disc;
  const uint32_t *union_ops = ops;
  ops += DDS_OP_ADR_JMP (ops[3]);

  if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    getsize_reserve (st, 4); /* DHEADER */
  bool alignment_offset_by_4 = false;
  if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    getsize_reserve (st, 8); /* EMHEADER + NEXTINT */
  else
    alignment_offset_by_4 = dds_stream_getsize_xcdr1_mutable_union_member_begin (st);
  if (!dds_stream_getsize_union_discriminant (st, insn, discaddr, &disc))
    return NULL;
  if (alignment_offset_by_4)
    st->align_off -= 4;

  if (union_has_serialized_case (insn, st->cdr_kind))
  {
    uint32_t const * const jeq_op = find_union_case (union_ops, disc);
    if (jeq_op)
    {
      if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
        getsize_reserve (st, 8); /* EMHEADER + NEXTINT */
      else
        alignment_offset_by_4 = dds_stream_getsize_xcdr1_mutable_union_member_begin (st);
      if (!dds_stream_getsize_union_case_value (st, baseaddr, jeq_op))
        return NULL;
      if (alignment_offset_by_4)
        st->align_off -= 4;
    }
  }
  if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
    getsize_reserve (st, 4); /* sentinel */
  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *dds_stream_getsize_uni (struct getsize_state *st, const char *discaddr, const char *baseaddr, const uint32_t *ops, uint32_t insn, bool mutable_union)
{
  if (mutable_union)
    return dds_stream_getsize_mutable_uni (st, discaddr, baseaddr, ops, insn);

  uint64_t disc;
  if (!dds_stream_getsize_union_discriminant (st, insn, discaddr, &disc))
    return NULL;
  const uint32_t *union_ops = ops;
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (!union_has_serialized_case (insn, st->cdr_kind))
    return ops;
  uint32_t const * const jeq_op = find_union_case (union_ops, disc);
  if (jeq_op && !dds_stream_getsize_union_case_value (st, baseaddr, jeq_op))
    return NULL;
  return ops;
}

static const uint32_t *dds_stream_getsize_adr (uint32_t insn, struct getsize_state *st, const char *data, const uint32_t *ops, enum cdr_member_scope scope)
{
  if (st->cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);

  const void *addr = data + ops[1];
  if (op_type_external (insn) || op_type_optional (insn) || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR)
  {
    addr = *(char **) addr;
    if (addr == NULL && !(op_type_optional (insn) || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR))
      return NULL;
  }

  bool alignment_offset_by_4 = false;
  if (op_type_optional (insn) && scope != CDR_PL_MEMBER)
  {
    bool present = (addr != NULL);
    if (st->xcdr_version != DDSI_RTPS_CDR_ENC_VERSION_1)
      getsize_reserve (st, 1);
    else
    {
      getsize_reserve_many (st, 4, 3);
      if (present && ((st->pos - st->align_off) % 8) != 0)
      {
        st->align_off += 4;
        alignment_offset_by_4 = true;
      }
    }
    if (!present)
    {
      return dds_stream_skip_adr_insns (insn, ops);
    }
  }
  assert (addr || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: getsize_reserve (st, 1); ops += 2; break;
    case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_2BY: getsize_reserve (st, 2); ops += 2; break;
    case DDS_SOP_VAL_4BY: getsize_reserve (st, 4); ops += 2; break;
    case DDS_SOP_VAL_8BY: getsize_reserve (st, 8); ops += 2; break;
    case DDS_SOP_VAL_16BY: getsize_reserve (st, 16); ops += 2; break;
    case DDS_SOP_VAL_ENU: getsize_reserve (st, DDS_OP_TYPE_SZ (insn)); ops += 3; break;
    case DDS_SOP_VAL_BMK: getsize_reserve (st, DDS_OP_TYPE_SZ (insn)); ops += 4; break;
    case DDS_SOP_VAL_STR:
      if (!dds_stream_getsize_string (st, (const char *) addr))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_WSTR:
      if (!dds_stream_getsize_wstring (st, (const wchar_t *) addr))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_BST:
      if (!dds_stream_getsize_bstring (st, (const char *) addr, ops[2] - 1))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_BWSTR:
      if (!dds_stream_getsize_bwstring (st, (const wchar_t *) addr, ops[2] - 1))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: ops = dds_stream_getsize_seq (st, addr, ops, insn); break;
    case DDS_SOP_VAL_ARR: ops = dds_stream_getsize_arr (st, addr, ops, insn); break;
    case DDS_SOP_VAL_UNI: ops = dds_stream_getsize_uni (st, addr, data, ops, insn, false); break;
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);

      /* skip DLC instruction for base type, so that the DHEADER is not
          serialized for base types */
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;

      /* The referenced value has its own extensibility and key projection. */
      if (!dds_stream_getsize_impl (st, addr, jsr_ops, key_scope_for_value (st->cdr_kind, jsr_ops)))
        return NULL;
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU: abort (); break; /* op type STU only supported as subtype */
  }

  if (alignment_offset_by_4)
    st->align_off -= 4;
  return ops;
}

static const uint32_t *dds_stream_getsize_delimited (struct getsize_state *st, const char *data, const uint32_t *ops, enum cdr_member_scope scope)
{
  getsize_reserve (st, 4);
  if (!(ops = dds_stream_getsize_impl (st, data, ops + 1, scope)))
    return NULL;
  return ops;
}

static bool dds_stream_getsize_xcdr1_pl_member (struct getsize_state *st, const char *data, const uint32_t *ops)
{
  const uint32_t *member_ops = plc_unwrap_union_member (ops);

  /* get flags from first member op */
  uint32_t flags = DDS_OP_FLAGS (member_ops[0]);
  bool is_key = flags & DDS_OP_FLAG_KEY;

  if (st->cdr_kind != CDR_KIND_DATA && !is_key)
    return true;

  bool alignment_offset_by_4 = false;
  getsize_reserve_many (st, 4, 3);
  if (((st->pos - st->align_off) % 8) != 0)
  {
    st->align_off += 4;
    alignment_offset_by_4 = true;
  }

  if (!(dds_stream_getsize_impl (st, data, ops, CDR_PL_MEMBER)))
    return false;

  if (alignment_offset_by_4)
    st->align_off -= 4;

  return true;
}

static bool dds_stream_getsize_xcdr2_pl_member (struct getsize_state *st, const char *data, const uint32_t *ops)
{
  const uint32_t *member_ops = plc_unwrap_union_member (ops);

  /* get flags from first member op */
  uint32_t flags = DDS_OP_FLAGS (member_ops[0]);
  bool is_key = flags & DDS_OP_FLAG_KEY;

  if (st->cdr_kind != CDR_KIND_DATA && !is_key)
    return true;

  uint32_t lc = get_length_code (ops);
  assert (lc <= LENGTH_CODE_ALSO_NEXTINT8);
  /* space for emheader */
  getsize_reserve (st, (lc != LENGTH_CODE_NEXTINT) ? 4 : 8);
  if (!(dds_stream_getsize_impl (st, data, ops, CDR_PL_MEMBER)))
    return false;
  return true;
}

static const uint32_t *dds_stream_getsize_pl_memberlist (struct getsize_state *st, const char *data, const uint32_t *ops)
{
  uint32_t insn;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_PLM: {
        uint32_t flags = DDS_PLM_FLAGS (insn);
        const uint32_t *plm_ops = ops + DDS_OP_ADR_PLM (insn);
        if (flags & DDS_OP_FLAG_BASE)
        {
          assert (plm_ops[0] == DDS_OP_PLC);
          plm_ops++; /* skip PLC op to go to first PLM for the base type */
          if (!dds_stream_getsize_pl_memberlist (st, data, plm_ops))
            return NULL;
        }
        else if (is_member_present (data, plm_ops))
        {
          if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          {
            if (!dds_stream_getsize_xcdr2_pl_member (st, data, plm_ops))
              return NULL;
          }
          else
          {
            if (!dds_stream_getsize_xcdr1_pl_member (st, data, plm_ops))
              return NULL;
          }
        }
        ops += 2;
        break;
      }
      default:
        abort (); /* other ops not supported at this point */
        break;
    }
  }
  return ops;
}

static const uint32_t *dds_stream_getsize_xcdr1_pl (struct getsize_state *st, const char *data, const uint32_t *ops)
{
  /* members, including members from base types */
  ops = dds_stream_getsize_pl_memberlist (st, data, ops);

  /* list-end parameter (4-byte aligned) */
  getsize_reserve (st, 4);

  return ops;
}

static const uint32_t *dds_stream_getsize_xcdr2_pl (struct getsize_state *st, const char *data, const uint32_t *ops)
{
  /* alloc space for dheader */
  getsize_reserve (st, 4);
  /* members, including members from base types */
  return dds_stream_getsize_pl_memberlist (st, data, ops);
}

static const uint32_t *dds_stream_getsize_plc (struct getsize_state *st, const char *data, const uint32_t *ops, enum cdr_member_scope scope)
{
  if (op_is_union_adr (*ops))
  {
    if (st->cdr_kind != CDR_KIND_DATA && !member_is_selected_key (*ops, scope))
      return dds_stream_skip_adr_insns (*ops, ops);
    return dds_stream_getsize_uni (st, data + ops[1], data, ops, *ops, true);
  }
  else if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return dds_stream_getsize_xcdr2_pl (st, data, ops);
  else
    return dds_stream_getsize_xcdr1_pl (st, data, ops);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_getsize_impl (struct getsize_state *st, const char *data, const uint32_t *ops0, enum cdr_member_scope scope)
{
  const uint32_t *ops = ops0;
  uint32_t insn;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_getsize_adr (insn, st, data, ops, scope);
        break;
      case DDS_SOP_JSR:
        if (!dds_stream_getsize_impl (st, data, ops + DDS_OP_JUMP (insn), scope))
          return NULL;
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          ops = dds_stream_getsize_delimited (st, data, ops, delimited_scope (scope));
        else
          ops = dds_stream_getsize_impl (st, data, ops + 1, delimited_scope (scope));
        break;
      case DDS_SOP_PLC:
        ops = dds_stream_getsize_plc (st, data, ops + 1, scope);
        break;
    }
  }
  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static size_t dds_stream_getsize_sample_impl (const char *data, const uint32_t *ops, enum dds_cdr_enc_version xcdr_version)
{
  struct getsize_state st = {
    .pos = 0,
    .align_off = 0,
    .alignmask = (xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2 ? 3 : 7),
    .cdr_kind = CDR_KIND_DATA,
    .xcdr_version = xcdr_version
  };
  if (dds_stream_getsize_impl (&st, data, ops, CDR_FIELDS) == NULL)
    return SIZE_MAX;
  assert (st.align_off == 0);
  return st.pos;
}

size_t dds_stream_getsize_sample (const char *data, const struct dds_cdrstream_desc *desc, enum dds_cdr_enc_version xcdr_version)
{
  return dds_stream_getsize_sample_impl (data, desc->ops.ops, xcdr_version);
}

ddsrt_nonnull ((1, 2, 3)) ddsrt_attribute_warn_unused_result
static bool dds_stream_getsize_key_impl (struct getsize_state *st, const uint32_t *ops, const void *src, uint16_t key_offset_count, const uint32_t * key_offset_insn)
{
  uint32_t insn = *ops;
  assert (DDS_OP (insn) == DDS_OP_ADR);
  assert (key_optimized_allowed (insn));
  void *addr = (char *) src + ops[1];

  if (op_type_external (insn) || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR)
  {
    addr = *(char **) addr;
    if (addr == NULL && DDS_OP_TYPE (insn) != DDS_SOP_VAL_STR && DDS_OP_TYPE (insn) != DDS_SOP_VAL_WSTR)
      return false;
  }

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: getsize_reserve (st, 1); break;
    case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_2BY: getsize_reserve (st, 2); break;
    case DDS_SOP_VAL_4BY: getsize_reserve (st, 4); break;
    case DDS_SOP_VAL_8BY: getsize_reserve (st, 8); break;
    case DDS_SOP_VAL_16BY: getsize_reserve (st, 16); break;
    case DDS_SOP_VAL_ENU:
    case DDS_SOP_VAL_BMK: getsize_reserve (st, DDS_OP_TYPE_SZ (insn)); break;
    case DDS_SOP_VAL_STR:
      if (!dds_stream_getsize_string (st, addr))
        return false;
      break;
    case DDS_SOP_VAL_WSTR:
      if (!dds_stream_getsize_wstring (st, addr))
        return false;
      break;
    case DDS_SOP_VAL_BST:
      if (!dds_stream_getsize_bstring (st, addr, ops[2] - 1))
        return false;
      break;
    case DDS_SOP_VAL_BWSTR:
      if (!dds_stream_getsize_bwstring (st, addr, ops[2] - 1))
        return false;
      break;
    case DDS_SOP_VAL_ARR: {
      const uint32_t num = ops[2];
      switch (DDS_OP_SUBTYPE (insn))
      {
        case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
          getsize_reserve_many (st, get_primitive_size (DDS_OP_SUBTYPE (insn)), num);
          break;
        case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
          if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          {
            /* getsize_reserve space for DHEADER */
            getsize_reserve (st, 4);
          }
          getsize_reserve_many (st, DDS_OP_TYPE_SZ (insn), num);
          break;
        default:
          abort ();
      }
      break;
    }
    case DDS_SOP_VAL_EXT: {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      if (!dds_stream_getsize_key_impl (st, jsr_ops, addr, --key_offset_count, ++key_offset_insn))
        return false;
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: {
      // When key contains a sequence, the non-optimized path is used
      abort ();
      break;
    }
    case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      /* Union keys use the regular size traversal. STU is only a subtype. */
      abort ();
      break;
    }
  }
  return true;
}

size_t dds_stream_getsize_key (const char *sample, const struct dds_cdrstream_desc *desc, enum dds_cdr_enc_version xcdr_version)
{
  if (desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, &dds_cdrstream_default_allocator))
      return SIZE_MAX;
    const size_t ret = dds_stream_getsize_key (sample, &tmp, xcdr_version);
    fini_standalone_keys (&tmp, &dds_cdrstream_default_allocator);
    return ret;
  }
  struct getsize_state st = {
    .pos = 0,
    .align_off = 0,
    .alignmask = (xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2 ? 3 : 7),
    .cdr_kind = CDR_KIND_KEY,
    .xcdr_version = xcdr_version
  };
  if (desc->flagset & DDS_TOPIC_KEY_USE_REGULAR)
  {
    /* For key fields that need key-mode traversal, determine the key CDR size
       using the regular function. */
    if (dds_stream_getsize_impl (&st, sample, desc->ops.ops, CDR_FIELDS) == NULL)
      return false;
  }
  else
  {
    /* Optimized implementation to write key in case all key members are in an aggregated
       type with final extensibility: iterate over keys in key descriptor. */
    for (uint32_t i = 0; i < desc->keys.nkeys; i++)
    {
      const uint32_t *insnp = desc->ops.ops + desc->keys.keys_definition_order[i].ops_offs;
      switch (DDS_OP (*insnp))
      {
        case DDS_SOP_KOF: {
          uint16_t n_offs = DDS_OP_LENGTH (*insnp);
          assert (n_offs > 0);
          if (!dds_stream_getsize_key_impl (&st, desc->ops.ops + insnp[1], sample, --n_offs, insnp + 2))
            return SIZE_MAX;
          break;
        }
        case DDS_SOP_ADR: {
          if (!dds_stream_getsize_key_impl (&st, insnp, sample, 0, NULL))
            return SIZE_MAX;
          break;
        }
        default:
          abort ();
          break;
      }
    }
  }
  return st.pos;
}

ddsrt_nonnull_all
static void malloc_sequence_buffer (dds_sequence_t *seq, const struct dds_cdrstream_allocator *allocator, uint32_t num, uint32_t elem_size)
{
  // Cast-to-size_t: with 32-bit size_t it has no effect, with a 64-bit size_t an oversize
  // num * elem_size will cause an allocation > 4GB but otherwise has no effect.
  // Normalize must prevent that oversize case and so at run-time this cast is useless but
  // harmless. However, there is a unit test that relies on it.
  const size_t size = num * (size_t) elem_size;
  // A nonempty sequence needs a buffer even when its native element stride is zero.
  seq->_buffer = allocator->malloc (elem_size == 0 ? 1 : size);
  seq->_release = true;
  seq->_maximum = num;
}

ddsrt_nonnull_all
static void grow_sequence_buffer_initialize (dds_sequence_t *seq, const struct dds_cdrstream_allocator *allocator, uint32_t num, uint32_t elem_size)
{
  // valid input for seq:
  //  (_maximum == 0 && _buffer == NULL)
  //  (_maximum == 0 && _buffer != NULL)
  //  (_maximum >  0 && _buffer != NULL)
  // if _buffer is a non-null pointer, it must point to memory
  // obtained from "allocator"
  //
  // cast-to-size_t see malloc_sequence_buffer
  const size_t size = num * (size_t) elem_size;
  const size_t off = seq->_maximum * (size_t) elem_size;
  seq->_buffer = allocator->realloc (seq->_buffer, elem_size == 0 ? 1 : size);
  seq->_release = true; // usually already true
  seq->_maximum = num;
  memset (seq->_buffer + off, 0, size - off);
}

/**
 * Sequences of types that possibly contain pointers are maintained in initialized form for all
 * allocated entries (i.e., up to _maximum), not just the occupied ones (i.e., up to _length).
 * This way there is no need to free any previously allocated memory when reusing the buffer
 * for a shorter sequence.
 *
 * The argument is that when the samples/buffers do get reused from one call to read() to the
 * next for complex types, this should reduce the number of memory allocations/frees and save
 * the cost of freeing the elements. The downside is higher memory usage, which the application
 * can avoid by using its buffers in a slightly different way, and the additional memcpy/memset
 * on realloc, but those operations are usually cheaper than trying to free the sample.
 */
ddsrt_nonnull_all
static void adjust_sequence_buffer_initialize (dds_sequence_t *seq, const struct dds_cdrstream_allocator *allocator, uint32_t num, uint32_t elem_size, enum sample_data_state *sample_state)
{
  // If num == 0, dds_stream_read_seq short-circuits
  assert (num > 0);
  if (*sample_state != SAMPLE_DATA_INITIALIZED)
  {
    // cast-to-size_t see malloc_sequence_buffer (here only for consistency)
    const size_t size = num * (size_t) elem_size;
    malloc_sequence_buffer (seq, allocator, num, elem_size);
    memset (seq->_buffer, 0, size);
    *sample_state = SAMPLE_DATA_INITIALIZED;
  }
  else
  {
    // Maintain max sequence length for broken applications that provided
    // a pre-allocated buffer and only set _length.  (Would anyone really
    // expect that to work?)
    if (seq->_length > seq->_maximum)
      seq->_maximum = seq->_length;
    // We own the buffer if _release, in which case we realloc if we need
    // more memory. We *take* ownership if we need memory but _maximum is
    // 0, which is how we support initializing with all zeros.
    if (num > seq->_maximum && (seq->_release || seq->_maximum == 0))
      grow_sequence_buffer_initialize (seq, allocator, num, elem_size);
  }
}

ddsrt_nonnull_all
static void adjust_sequence_buffer (dds_sequence_t *seq, const struct dds_cdrstream_allocator *allocator, uint32_t num, uint32_t elem_size, enum sample_data_state *sample_state)
{
  // Reduced version of adjust_sequence_buffer_initialize that avoids
  // memsetting when we know it won't matter, e.g. a sequence of ints
  // won't cause any trouble if the bits between _length and _maximum
  // remain garbage.
  assert (num > 0);
  if (*sample_state != SAMPLE_DATA_INITIALIZED)
  {
    malloc_sequence_buffer (seq, allocator, num, elem_size);
  }
  else
  {
    if (seq->_length > seq->_maximum)
      seq->_maximum = seq->_length;
    if (num > seq->_maximum && (seq->_release || seq->_maximum == 0))
    {
      allocator->free (seq->_buffer);
      malloc_sequence_buffer (seq, allocator, num, elem_size);
      *sample_state = SAMPLE_DATA_UNINITIALIZED;
    }
  }
}

/**
 * @param[in,out] is                  input stream
 * @param[out]    param_mid  parameter id if return is true, else left unchanged
 * @param[out]    param_len  parameter length if return is true, else left unchanged
 * @return true if a parameter was read, false if parameter list end marker was read */
ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1))
static bool stream_read_xcdr1_paramheader (dds_istream_t *is, uint32_t *param_mid, uint32_t *param_len)
{
  assert (param_len);
  dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, 4));
  uint16_t phdr = dds_is_get2 (is);
  uint16_t slen = dds_is_get2 (is);
  if ((phdr & DDS_XCDR1_PL_SHORT_PID_MASK) == DDS_XCDR1_PL_SHORT_PID_LIST_END)
    return false;
  else if ((phdr & DDS_XCDR1_PL_SHORT_PID_MASK) == DDS_XCDR1_PL_SHORT_PID_EXTENDED)
  {
    uint32_t ehdr = dds_is_get4 (is);
    if (param_mid)
      *param_mid = ehdr & DDS_XCDR1_PL_LONG_MID_MASK;
    *param_len = dds_is_get4 (is);
    return true;
  }
  else
  {
    if (param_mid)
      *param_mid = (phdr & DDS_XCDR1_PL_SHORT_PID_MASK);
    *param_len = (uint32_t) slen;
    return true;
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool stream_is_member_present (dds_istream_t *is, uint32_t *param_len)
{
  if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
  {
    if (stream_read_xcdr1_paramheader (is, NULL, param_len))
      return *param_len > 0;
    *param_len = 0;
    return false;
  }
  else
  {
    *param_len = 0;
    return dds_is_get1 (is);
  }
}

ddsrt_nonnull_all
static void initialize_sequence (dds_sequence_t *seq, enum sample_data_state sample_state)
{
  if (sample_state != SAMPLE_DATA_INITIALIZED)
  {
    seq->_buffer = NULL;
    seq->_maximum = 0;
    seq->_release = true;
  }
  seq->_length = 0;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *initialize_and_skip_sequence_insns (dds_sequence_t *seq, const uint32_t *ops, enum sample_data_state sample_state)
{
  initialize_sequence (seq, sample_state);
  return skip_sequence_insns (ops);
}

static const uint32_t *dds_stream_skip_sequence (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
  ddsrt_attribute_warn_unused_result ddsrt_nonnull_all;

static void dds_stream_skip_data (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
  ddsrt_nonnull_all;

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_seq (dds_istream_t *is, char * restrict addr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  dds_sequence_t * const seq = (dds_sequence_t *) addr;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  const uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  const uint32_t bound = bound_op ? ops[2] : UINT32_MAX;
  assert (bound > 0);
  uint32_t collection_end = 0;
  if (is_dheader_needed (subtype, is->m_xcdr_version))
  {
    const uint32_t size = dds_is_get4 (is);
    collection_end = is->m_index + size;
  }

  const uint32_t num_cdr = dds_is_get4 (is);
  if (num_cdr == 0)
    return initialize_and_skip_sequence_insns (seq, ops, sample_state);

  uint32_t num = num_cdr;
  if (num_cdr > bound)
  {
    switch (tryconstruct_mode (insn, false))
    {
      case TC_REJECT:
      case TC_DISCARD:
        // if oversize, try-construct for the sequence must be TRIM/DEF
        assert (0);
      case TC_TRIM:
        num = bound;
        break;
      case TC_USE_DEFAULT:
        initialize_sequence (seq, sample_state);
        is->m_index -= (is_dheader_needed (subtype, is->m_xcdr_version) ? 8 : 4);
        return dds_stream_skip_sequence (is, ops, cdr_kind);
    }
  }
  assert (num > 0);

  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY: {
      const uint32_t elem_size = get_primitive_size (subtype);
      adjust_sequence_buffer (seq, allocator, num, elem_size, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      dds_is_get_bytes (is, seq->_buffer, seq->_length, elem_size);
      if (seq->_length < num_cdr)
        dds_stream_skip_forward (is, num_cdr - seq->_length, elem_size);
      return ops + 2 + bound_op;
    }
    case DDS_SOP_VAL_WCHAR: {
      adjust_sequence_buffer (seq, allocator, num, sizeof (wchar_t), &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      for (uint32_t i = 0; i < seq->_length; i++)
        ((wchar_t *) seq->_buffer)[i] = (wchar_t) dds_is_get2 (is);
      if (seq->_length < num_cdr)
        dds_stream_skip_forward (is, num_cdr - seq->_length, 2);
      return ops + 2 + bound_op;
    }
    case DDS_SOP_VAL_ENU: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      adjust_sequence_buffer (seq, allocator, num, 4, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      switch (elem_size)
      {
        case 1:
          for (uint32_t i = 0; i < seq->_length; i++)
            ((uint32_t *) seq->_buffer)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get1 (is));
          break;
        case 2:
          for (uint32_t i = 0; i < seq->_length; i++)
            ((uint32_t *) seq->_buffer)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get2 (is));
          break;
        case 4:
          dds_is_get_bytes (is, seq->_buffer, seq->_length, elem_size);
          break;
      }
      if (seq->_length < num_cdr)
        dds_stream_skip_forward (is, num_cdr - seq->_length, elem_size);
      return ops + 3 + bound_op;
    }
    case DDS_SOP_VAL_BMK: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      adjust_sequence_buffer (seq, allocator, num, elem_size, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      dds_is_get_bytes (is, seq->_buffer, seq->_length, elem_size);
      if (seq->_length < num_cdr)
        dds_stream_skip_forward (is, num_cdr - seq->_length, elem_size);
      return ops + 4 + bound_op;
    }
    case DDS_SOP_VAL_STR: {
      adjust_sequence_buffer_initialize (seq, allocator, num, sizeof (char *), &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      char **ptr = (char **) seq->_buffer;
      for (uint32_t i = 0; i < seq->_length; i++)
        ptr[i] = dds_stream_reuse_string (is, ptr[i], allocator, sample_state);
      for (uint32_t i = seq->_length; i < num_cdr; i++)
        dds_stream_skip_string (is);
      return ops + 2 + bound_op;
    }
    case DDS_SOP_VAL_WSTR: {
      adjust_sequence_buffer_initialize (seq, allocator, num, sizeof (wchar_t *), &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      wchar_t **ptr = (wchar_t **) seq->_buffer;
      for (uint32_t i = 0; i < seq->_length; i++)
        ptr[i] = dds_stream_reuse_wstring (is, ptr[i], allocator, sample_state);
      for (uint32_t i = seq->_length; i < num_cdr; i++)
        dds_stream_skip_wstring (is);
      return ops + 2 + bound_op;
    }
    case DDS_SOP_VAL_BST: {
      const uint32_t elem_size = ops[2 + bound_op];
      adjust_sequence_buffer (seq, allocator, num, elem_size, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      char *ptr = (char *) seq->_buffer;
      for (uint32_t i = 0; i < seq->_length; i++)
        (void) dds_stream_reuse_string_bound (is, ptr + i * elem_size, elem_size);
      for (uint32_t i = seq->_length; i < num_cdr; i++)
        dds_stream_skip_string (is);
      return ops + 3 + bound_op;
    }
    case DDS_SOP_VAL_BWSTR: {
      const uint32_t elem_size = (uint32_t) sizeof (wchar_t) * ops[2 + bound_op];
      assert (elem_size > 0);
      const uint32_t strbound = ops[2 + bound_op];
      adjust_sequence_buffer (seq, allocator, num, elem_size, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      wchar_t *ptr = (wchar_t *) seq->_buffer;
      for (uint32_t i = 0; i < seq->_length; i++)
        (void) dds_stream_reuse_wstring_bound (is, ptr + i * strbound, strbound);
      for (uint32_t i = seq->_length; i < num_cdr; i++)
        dds_stream_skip_wstring (is);
      return ops + 3 + bound_op;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t elem_size = ops[2 + bound_op];
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
      uint32_t const * const jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
      adjust_sequence_buffer_initialize (seq, allocator, num, elem_size, &sample_state);
      seq->_length = (num <= seq->_maximum) ? num : seq->_maximum;
      ops += (jmp ? jmp : (4 + bound_op)); /* FIXME: why would jmp be 0? */
      if (*jsr_ops == DDS_OP_RTS)
        return ops;
      char *ptr = (char *) seq->_buffer;
      for (uint32_t i = 0; i < seq->_length; i++)
        (void) dds_stream_read_impl (is, ptr + i * elem_size, allocator, mid_table, jsr_ops, key_scope_for_type (subtype), cdr_kind, sample_state);
      if (seq->_length < num_cdr)
      {
        // XCDR2 delimits the entire collection. XCDR1 requires walking each remaining element.
        if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          is->m_index = collection_end;
        else
          for (uint32_t i = seq->_length; i < num_cdr; i++)
            dds_stream_skip_data (is, jsr_ops, cdr_kind, key_scope_for_type (subtype));
      }
      return ops;
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_arr (dds_istream_t *is, char * restrict addr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  if (is_dheader_needed (subtype, is->m_xcdr_version))
  {
    /* skip DHEADER */
    dds_is_get4 (is);
  }
  const uint32_t num = ops[2];
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY: {
      const uint32_t elem_size = get_primitive_size (subtype);
      dds_is_get_bytes (is, addr, num, elem_size);
      return ops + 3;
    }
    case DDS_SOP_VAL_WCHAR: {
      for (uint32_t i = 0; i < num; i++)
         ((wchar_t *) addr)[i] = (wchar_t) dds_is_get2 (is);
      return ops + 3;
    }
    case DDS_SOP_VAL_ENU: {
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1:
          for (uint32_t i = 0; i < num; i++)
             ((uint32_t *) addr)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get1 (is));
          break;
        case 2:
          for (uint32_t i = 0; i < num; i++)
             ((uint32_t *) addr)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get2 (is));
          break;
        case 4:
          dds_is_get_bytes (is, addr, num, 4);
          break;
        default:
          abort ();
      }
      return ops + 4;
    }
    case DDS_SOP_VAL_BMK: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      dds_is_get_bytes (is, addr, num, elem_size);
      return ops + 5;
    }
    case DDS_SOP_VAL_STR: {
      char **ptr = (char **) addr;
      for (uint32_t i = 0; i < num; i++)
        ptr[i] = dds_stream_reuse_string (is, ptr[i], allocator, sample_state);
      return ops + 3;
    }
    case DDS_SOP_VAL_WSTR: {
      wchar_t **ptr = (wchar_t **) addr;
      for (uint32_t i = 0; i < num; i++)
        ptr[i] = dds_stream_reuse_wstring (is, ptr[i], allocator, sample_state);
      return ops + 3;
    }
    case DDS_SOP_VAL_BST: {
      char *ptr = (char *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (void) dds_stream_reuse_string_bound (is, ptr + i * elem_size, elem_size);
      return ops + 5;
    }
    case DDS_SOP_VAL_BWSTR: {
      wchar_t *ptr = (wchar_t *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (void) dds_stream_reuse_wstring_bound (is, ptr + i * elem_size, elem_size);
      return ops + 5;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        (void) dds_stream_read_impl (is, addr + i * elem_size, allocator, mid_table, jsr_ops, key_scope_for_type (subtype), cdr_kind, sample_state);
      return ops + (jmp ? jmp : 5);
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

ddsrt_nonnull_all
static void dds_stream_read_union_case_value (dds_istream_t *is, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, uint32_t const * const jeq_op, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
  void *valaddr = baseaddr + jeq_op[2];

  if (op_type_external (jeq_op[0]))
    dds_stream_union_member_alloc_external (jeq_op, valtype, &valaddr, allocator, &sample_state);

  /* A key-only read may leave members of an aggregate arm untouched. On a
     discriminator change their storage can contain bytes from the old arm. */
  if (cdr_kind != CDR_KIND_DATA && sample_state == SAMPLE_DATA_UNINITIALIZED &&
      (valtype == DDS_SOP_VAL_STU || valtype == DDS_SOP_VAL_UNI || valtype == DDS_SOP_VAL_ARR))
  {
    assert (DDS_OP (jeq_op[0]) == DDS_OP_JEQ4);
    memset (valaddr, 0, get_jeq4_type_size (valtype, jeq_op));
    sample_state = SAMPLE_DATA_INITIALIZED;
  }

  switch (valtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: *((uint8_t *) valaddr) = dds_is_get1 (is); break;
    case DDS_SOP_VAL_2BY: *((uint16_t *) valaddr) = dds_is_get2 (is); break;
    case DDS_SOP_VAL_4BY: *((uint32_t *) valaddr) = dds_is_get4 (is); break;
    case DDS_SOP_VAL_8BY: *((uint64_t *) valaddr) = dds_is_get8 (is); break;
    case DDS_SOP_VAL_16BY: *((ddsrt_uint128_t *) valaddr) = dds_is_get16 (is); break;
    case DDS_SOP_VAL_WCHAR: *((wchar_t *) valaddr) = (wchar_t) dds_is_get2 (is); break;
    case DDS_SOP_VAL_ENU:
      switch (DDS_OP_TYPE_SZ (jeq_op[0]))
      {
        case 1: *((uint32_t *) valaddr) = dds_stream_enum_value_from_image (jeq_op, dds_is_get1 (is)); break;
        case 2: *((uint32_t *) valaddr) = dds_stream_enum_value_from_image (jeq_op, dds_is_get2 (is)); break;
        case 4: *((uint32_t *) valaddr) = dds_is_get4 (is); break;
        default: abort ();
      }
      break;
    case DDS_SOP_VAL_STR:
      *(char **) valaddr = dds_stream_reuse_string (is, *((char **) valaddr), allocator, sample_state);
      break;
    case DDS_SOP_VAL_WSTR:
      *(wchar_t **) valaddr = dds_stream_reuse_wstring (is, *((wchar_t **) valaddr), allocator, sample_state);
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_BMK:
      (void) dds_stream_read_impl (is, valaddr, allocator, mid_table, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), key_scope_for_type (valtype), cdr_kind, sample_state);
      break;
    case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t *jsr_ops = jeq_op + DDS_OP_ADR_JSR (jeq_op[0]);
      (void) dds_stream_read_impl (is, valaddr, allocator, mid_table, jsr_ops, key_scope_for_type (valtype), cdr_kind, sample_state);
      break;
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
}

static bool stream_read_xcdr2_mmember_header (dds_istream_t *is, uint32_t *m_id, uint32_t *next_off)
{
  uint32_t em_hdr = dds_is_get4 (is);
  uint32_t lc = EMHEADER_LENGTH_CODE (em_hdr), msz;
  *m_id = EMHEADER_MEMBERID (em_hdr);
  switch (lc)
  {
    case LENGTH_CODE_1B: case LENGTH_CODE_2B: case LENGTH_CODE_4B: case LENGTH_CODE_8B:
      msz = 1u << lc;
      break;
    case LENGTH_CODE_NEXTINT:
      msz = dds_is_get4 (is);
      break;
    case LENGTH_CODE_ALSO_NEXTINT: case LENGTH_CODE_ALSO_NEXTINT4: case LENGTH_CODE_ALSO_NEXTINT8:
      msz = dds_is_peek4 (is);
      if (lc > LENGTH_CODE_ALSO_NEXTINT)
        msz <<= (lc - 4);
      msz += 4;
      break;
    default:
      abort ();
  }
  *next_off = is->m_index + msz;
  return *next_off <= is->m_size;
}

static const uint32_t *dds_stream_read_union_discriminant (dds_istream_t *is, char *discaddr, char *baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state *sample_state)
{
  const uint32_t insn = *ops;
  const uint64_t disc = read_union_discriminant (is, insn);
  const bool discriminator_only = !union_has_serialized_case (insn, cdr_kind);
  if (discriminator_only && *sample_state == SAMPLE_DATA_INITIALIZED && disc == load_union_discriminant (discaddr, insn))
    return NULL; /* The active non-key arm belongs to the caller. */

  const uint32_t *jeq_op = stream_union_switch_case (insn, disc, discaddr, baseaddr, allocator, ops, sample_state);
  if (discriminator_only && jeq_op)
    dds_stream_default_union_case (baseaddr, allocator, mid_table, jeq_op, SAMPLE_DATA_KEY_DEFAULT);
  return jeq_op;
}

static const uint32_t *dds_stream_read_mutable_uni_xcdr2 (dds_istream_t *is, char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  uint32_t pl_sz = dds_is_get4 (is);
  const uint32_t pl_end = is->m_index + pl_sz;
  dds_istream_t is1 = *is;
  is1.m_size = pl_end;

  uint32_t m_id, next_off;
  (void) stream_read_xcdr2_mmember_header (&is1, &m_id, &next_off);
  dds_istream_t disc_is = is1;
  disc_is.m_size = next_off;
  const uint32_t *jeq_op = dds_stream_read_union_discriminant (&disc_is, discaddr, baseaddr, allocator, mid_table, ops, cdr_kind, &sample_state);
  is1.m_index = next_off;
  ops += DDS_OP_ADR_JMP (ops[3]);

  if (union_has_serialized_case (insn, cdr_kind) && is1.m_index < pl_end)
  {
    (void) stream_read_xcdr2_mmember_header (&is1, &m_id, &next_off);
    dds_istream_t member_is = is1;
    member_is.m_size = next_off;
    if (jeq_op)
      dds_stream_read_union_case_value (&member_is, baseaddr, allocator, mid_table, jeq_op, cdr_kind, sample_state);
    is1.m_index = next_off;
  }
  else if (union_has_serialized_case (insn, cdr_kind) && jeq_op)
    dds_stream_default_union_case (baseaddr, allocator, mid_table, jeq_op, sample_state);

  is->m_index = pl_end;
  return ops;
}

static const uint32_t *dds_stream_read_mutable_uni_xcdr1 (dds_istream_t *is, char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  uint32_t param_mid, param_len;
  const bool have_disc = stream_read_xcdr1_paramheader (is, &param_mid, &param_len);
  assert (have_disc);
  assert (param_mid == 0);
  (void) have_disc;
  dds_istream_t disc_is = *is;
  disc_is.m_buffer += disc_is.m_index;
  disc_is.m_index = 0;
  disc_is.m_size = param_len;
  const uint32_t *jeq_op = dds_stream_read_union_discriminant (&disc_is, discaddr, baseaddr, allocator, mid_table, ops, cdr_kind, &sample_state);
  is->m_index += param_len;
  ops += DDS_OP_ADR_JMP (ops[3]);

  if (stream_read_xcdr1_paramheader (is, &param_mid, &param_len))
  {
    dds_istream_t member_is = *is;
    member_is.m_buffer += member_is.m_index;
    member_is.m_index = 0;
    member_is.m_size = param_len;
    if (union_has_serialized_case (insn, cdr_kind) && jeq_op)
      dds_stream_read_union_case_value (&member_is, baseaddr, allocator, mid_table, jeq_op, cdr_kind, sample_state);
    is->m_index += param_len;
    const bool have_extra_member = stream_read_xcdr1_paramheader (is, &param_mid, &param_len);
    assert (!have_extra_member);
    (void) have_extra_member;
  }
  else if (union_has_serialized_case (insn, cdr_kind) && jeq_op)
    dds_stream_default_union_case (baseaddr, allocator, mid_table, jeq_op, sample_state);
  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_uni (dds_istream_t *is, char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, bool mutable_union, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  if (mutable_union)
  {
    if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
      return dds_stream_read_mutable_uni_xcdr2 (is, discaddr, baseaddr, allocator, mid_table, ops, insn, cdr_kind, sample_state);
    else
      return dds_stream_read_mutable_uni_xcdr1 (is, discaddr, baseaddr, allocator, mid_table, ops, insn, cdr_kind, sample_state);
  }

  const uint32_t *jeq_op = dds_stream_read_union_discriminant (is, discaddr, baseaddr, allocator, mid_table, ops, cdr_kind, &sample_state);
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (!union_has_serialized_case (insn, cdr_kind))
    return ops;
  if (jeq_op)
    dds_stream_read_union_case_value (is, baseaddr, allocator, mid_table, jeq_op, cdr_kind, sample_state);
  return ops;
}

ddsrt_nonnull_all
static void dds_stream_alloc_external (const uint32_t *ops, uint32_t insn, void ** addr, const struct dds_cdrstream_allocator *allocator, enum cdr_data_kind cdr_kind, enum sample_data_state * sample_state)
{
  uint32_t sz = get_adr_type_size (insn, ops);
  if (*sample_state != SAMPLE_DATA_INITIALIZED || *((char **) *addr) == NULL)
  {
    *((char **) *addr) = allocator->malloc (sz);
    if (cdr_kind == CDR_KIND_DATA)
      *sample_state = SAMPLE_DATA_UNINITIALIZED;
    else
    {
      /* A key-only read can skip fields within an external aggregate. Leave
         their pointers in a state that is safe to reuse and free. */
      memset (*((char **) *addr), 0, sz);
      *sample_state = SAMPLE_DATA_INITIALIZED;
    }
  }
  *addr = *((char **) *addr);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline const uint32_t *stream_skip_member_insns (uint32_t insn, char * restrict data, void * restrict addr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum sample_data_state sample_state)
{
  if (sample_state == SAMPLE_DATA_INITIALIZED)
    return stream_free_sample_adr (insn, data, allocator, ops, CDR_KIND_DATA);

  *((char **) addr) = NULL;
  return dds_stream_skip_adr_insns (insn, ops);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline const uint32_t *dds_stream_read_adr (uint32_t insn, dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  void *addr = data + ops[1];

  // In case of reading key CDR, we don't initialize non-key members. This includes not
  // malloc'ing external members (which should always be non-NULL), because it would
  // not make sense to require allocations for non-key members in an invalid sample.
  if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);

  dds_istream_t is1 = *is;
  uint32_t param_len = 0;
  if (op_type_optional (insn) && scope != CDR_PL_MEMBER)
  {
    if (!stream_is_member_present (&is1, &param_len))
    {
      is->m_index = is1.m_index + param_len; // param_len is 0 for XCDR2
      return stream_skip_member_insns (insn, data, addr, allocator, ops, sample_state);
    }
    if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
    {
      // increase istream index for member header
      is->m_index = is1.m_index;

      // Move buffer in temporary istream `is1` to start of parameter value and
      // set size to param length, so that alignment is reset to 0
      is1.m_buffer += is1.m_index;
      is1.m_index = 0;
      is1.m_size = param_len;
    }
  }

  if (op_type_external (insn))
    dds_stream_alloc_external (ops, insn, &addr, allocator, cdr_kind, &sample_state);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: *((uint8_t *) addr) = dds_is_get1 (&is1); ops += 2; break;
    case DDS_SOP_VAL_2BY: *((uint16_t *) addr) = dds_is_get2 (&is1); ops += 2; break;
    case DDS_SOP_VAL_4BY: *((uint32_t *) addr) = dds_is_get4 (&is1); ops += 2; break;
    case DDS_SOP_VAL_8BY: *((uint64_t *) addr) = dds_is_get8 (&is1); ops += 2; break;
    case DDS_SOP_VAL_16BY: *((ddsrt_uint128_t *) addr) = dds_is_get16 (&is1); ops += 2; break;
    case DDS_SOP_VAL_WCHAR: *((wchar_t *) addr) = (wchar_t) dds_is_get2 (&is1); ops += 2; break;
    case DDS_SOP_VAL_STR: *((char **) addr) = dds_stream_reuse_string (&is1, *((char **) addr), allocator, sample_state); ops += 2; break;
    case DDS_SOP_VAL_WSTR: *((wchar_t **) addr) = dds_stream_reuse_wstring (&is1, *((wchar_t **) addr), allocator, sample_state); ops += 2; break;
    case DDS_SOP_VAL_BST: (void) dds_stream_reuse_string_bound (&is1, (char *) addr, ops[2]); ops += 3; break;
    case DDS_SOP_VAL_BWSTR: (void) dds_stream_reuse_wstring_bound (&is1, (wchar_t *) addr, ops[2]); ops += 3; break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: ops = dds_stream_read_seq (&is1, addr, allocator, mid_table, ops, insn, cdr_kind, sample_state); break;
    case DDS_SOP_VAL_ARR: ops = dds_stream_read_arr (&is1, addr, allocator, mid_table, ops, insn, cdr_kind, sample_state); break;
    case DDS_SOP_VAL_UNI: ops = dds_stream_read_uni (&is1, addr, data, allocator, mid_table, ops, insn, false, cdr_kind, sample_state); break;
    case DDS_SOP_VAL_ENU: {
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *((uint32_t *) addr) = dds_stream_enum_value_from_image (ops, dds_is_get1 (&is1)); break;
        case 2: *((uint32_t *) addr) = dds_stream_enum_value_from_image (ops, dds_is_get2 (&is1)); break;
        case 4: *((uint32_t *) addr) = dds_is_get4 (&is1); break;
        default: abort ();
      }
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_BMK: {
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *((uint8_t *) addr) = dds_is_get1 (&is1); break;
        case 2: *((uint16_t *) addr) = dds_is_get2 (&is1); break;
        case 4: *((uint32_t *) addr) = dds_is_get4 (&is1); break;
        case 8: *((uint64_t *) addr) = dds_is_get8 (&is1); break;
        default: abort ();
      }
      ops += 4;
      break;
    }
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);

      /* skip DLC instruction for base type, handle as if it is final because the base type's
         members follow the derived types members without an extra DHEADER */
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;

      (void) dds_stream_read_impl (&is1, addr, allocator, mid_table, jsr_ops, key_scope_for_value (cdr_kind, jsr_ops), cdr_kind, sample_state);
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU: abort(); break; /* op type STU only supported as subtype */
  }

  if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 && op_type_optional (insn) && scope != CDR_PL_MEMBER)
    is->m_index += param_len;
  else
    is->m_index = is1.m_index;

  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_adr_insns (uint32_t insn, const uint32_t *ops)
{
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return ops + 2;
    case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_ENU:
      return ops + 3;
    case DDS_SOP_VAL_BMK:
      return ops + 4;
    case DDS_SOP_VAL_SEQ:
    case DDS_SOP_VAL_BSQ:
      return skip_sequence_insns (ops);
    case DDS_SOP_VAL_ARR:
      return skip_array_insns (ops);
    case DDS_SOP_VAL_UNI: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      return ops + (jmp ? jmp : 4); /* FIXME: jmp cannot be 0? */
    }
    case DDS_SOP_VAL_EXT: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
      return ops + (jmp ? jmp : 3);
    }
    case DDS_SOP_VAL_STU: {
      abort(); /* op type STU only supported as subtype */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_adr_insns_default (uint32_t insn, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  void *addr = data + ops[1];
  /* FIXME: currently only implicit default values are used, this code should be
     using default values that are specified in the type definition */

  /* Free memory in sample and set pointer to null in case of optional member. */
  if (op_type_optional (insn) || (op_type_external (insn) && sample_state == SAMPLE_DATA_KEY_DEFAULT))
    return stream_skip_member_insns (insn, data, addr, allocator, ops, sample_state);

  if (op_type_external (insn))
    dds_stream_alloc_external (ops, insn, &addr, allocator, CDR_KIND_DATA, &sample_state);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: *(uint8_t *) addr = 0; return ops + 2;
    case DDS_SOP_VAL_2BY: *(uint16_t *) addr = 0; return ops + 2;
    case DDS_SOP_VAL_4BY: *(uint32_t *) addr = 0; return ops + 2;
    case DDS_SOP_VAL_8BY: *(uint64_t *) addr = 0; return ops + 2;
    case DDS_SOP_VAL_16BY: memset (addr, 0, 16); return ops + 2;
    case DDS_SOP_VAL_WCHAR: *(wchar_t *) addr = L'\0'; return ops + 2;
    case DDS_SOP_VAL_STR: dds_stream_default_string (addr, allocator, sample_state); return ops + 2;
    case DDS_SOP_VAL_WSTR: dds_stream_default_wstring (addr, allocator, sample_state); return ops + 2;
    case DDS_SOP_VAL_BST: ((char *) addr)[0] = '\0'; return ops + 3;
    case DDS_SOP_VAL_BWSTR: ((wchar_t *) addr)[0] = L'\0'; return ops + 3;
    case DDS_SOP_VAL_ENU: *(uint32_t *) addr = dds_stream_enum_default_value (mid_table, ops, ops[2]); return ops + 3;
    case DDS_SOP_VAL_BMK: {
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *(uint8_t *) addr = 0; break;
        case 2: *(uint16_t *) addr = 0; break;
        case 4: *(uint32_t *) addr = 0; break;
        default: /* case 8: */ *(uint64_t *) addr = 0; break;
      }
      return ops + 4;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: {
      dds_sequence_t * const seq = (dds_sequence_t *) addr;
      return initialize_and_skip_sequence_insns (seq, ops, sample_state);
    }
    case DDS_SOP_VAL_ARR: {
      return skip_array_insns_default (insn, addr, allocator, mid_table, ops, sample_state);
    }
    case DDS_SOP_VAL_UNI: {
      return skip_union_insns_default (insn, addr, data, allocator, mid_table, ops, sample_state);
    }
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
      (void) dds_stream_skip_insns_default (addr, allocator, mid_table, jsr_ops, sample_state);
      return ops + (jmp ? jmp : 3);
    }
    case DDS_SOP_VAL_STU: {
      abort(); /* op type STU only supported as subtype */
      break;
    }
  }

  return NULL;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_delimited_insns_default (char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  return dds_stream_skip_insns_default (data, allocator, mid_table, ++ops, sample_state);
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_pl_memberlist_insns_default (char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops0, enum sample_data_state sample_state)
{
  const uint32_t *ops = ops0;
  uint32_t insn;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_PLM: {
        uint32_t flags = DDS_PLM_FLAGS (insn);
        const uint32_t *plm_ops = ops + DDS_OP_ADR_PLM (insn);
        if (flags & DDS_OP_FLAG_BASE)
        {
          assert (plm_ops[0] == DDS_OP_PLC);
          plm_ops++; /* skip PLC op to go to first PLM for the base type */
          (void) dds_stream_skip_pl_memberlist_insns_default (data, allocator, mid_table, plm_ops, sample_state);
        }
        else
        {
          (void) dds_stream_skip_insns_default (data, allocator, mid_table, plm_ops, sample_state);
        }
        ops += 2;
        break;
      }
      default:
        abort (); /* other ops not supported at this point */
        break;
    }
  }
  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_plc_insns_default (char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  if (op_is_union_adr (*ops))
    return dds_stream_skip_adr_insns_default (*ops, data, allocator, mid_table, ops, sample_state);
  else
    return dds_stream_skip_pl_memberlist_insns_default (data, allocator, mid_table, ops, sample_state);
}

ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_insns_default (char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum sample_data_state sample_state)
{
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        ops = dds_stream_skip_adr_insns_default (insn, data, allocator, mid_table, ops, sample_state);
        break;
      }
      case DDS_SOP_JSR: {
        (void) dds_stream_skip_insns_default (data, allocator, mid_table, ops + DDS_OP_JUMP (insn), sample_state);
        ops++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        ops = dds_stream_skip_delimited_insns_default (data, allocator, mid_table, ops, sample_state);
        break;
      case DDS_SOP_PLC:
        ops = dds_stream_skip_plc_insns_default (data, allocator, mid_table, ops + 1, sample_state);
        break;
    }
  }
  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_delimited (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state, enum cdr_member_scope scope)
{
  uint32_t delimited_offs = is->m_index, insn, delimited_sz = is->m_size - is->m_index;
  ops++; // skip DLC op
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        /* A serialized key contains every selected field. An external key
           with zero wire width still needs storage at the end of a DHEADER. */
        ops = (cdr_kind != CDR_KIND_DATA || is->m_index - delimited_offs < delimited_sz)
          ? dds_stream_read_adr (insn, is, data, allocator, mid_table, ops, scope, cdr_kind, sample_state)
          : dds_stream_skip_adr_insns_default (insn, data, allocator, mid_table, ops, sample_state);
        break;
      }
      case DDS_SOP_JSR: {
        (void) dds_stream_read_impl (is, data, allocator, mid_table, ops + DDS_OP_JUMP (insn), scope, cdr_kind, sample_state);
        ops++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_DLC: case DDS_SOP_PLC: case DDS_SOP_PLM: case DDS_SOP_MID: {
        abort ();
        break;
      }
    }
  }
  /* Skip remainder of serialized data for this appendable type */
  if (delimited_sz > is->m_index - delimited_offs)
    is->m_index += delimited_sz - (is->m_index - delimited_offs);
  return ops;
}

ddsrt_nonnull_all
static bool dds_stream_read_pl_member (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, uint32_t m_id, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  uint32_t insn, ops_csr = 0;
  bool found = false;

  /* FIXME: continue finding the member in the ops member list starting from the last
      found one, because in many cases the members will be in the data sequentially */
  while (!found && (insn = ops[ops_csr]) != DDS_OP_RTS)
  {
    assert (DDS_OP (insn) == DDS_OP_PLM);
    uint32_t flags = DDS_PLM_FLAGS (insn);
    const uint32_t *plm_ops = ops + ops_csr + DDS_OP_ADR_PLM (insn);
    if (flags & DDS_OP_FLAG_BASE)
    {
      assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
      plm_ops++; /* skip PLC to go to first PLM from base type */
      found = dds_stream_read_pl_member (is, data, allocator, mid_table, m_id, plm_ops, cdr_kind, sample_state);
    }
    else if (ops[ops_csr + 1] == m_id)
    {
      (void) dds_stream_read_impl (is, data, allocator, mid_table, plm_ops, CDR_PL_MEMBER, cdr_kind, sample_state);
      found = true;
      break;
    }
    ops_csr += 2;
  }
  return found;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_xcdr1_pl (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  uint32_t param_mid, param_len;
  while (stream_read_xcdr1_paramheader (is, &param_mid, &param_len))
  {
    if (param_len == 0 && cdr_kind == CDR_KIND_DATA)
      continue;

    // Move buffer in temporary istream `is1` to start of parameter value and
    // set size to param length, so that alignment is reset to 0
    dds_istream_t is1 = *is;
    is1.m_buffer += is1.m_index;
    is1.m_index = 0;
    is1.m_size = param_len;

    // find member and deserialize
    (void) dds_stream_read_pl_member (&is1, data, allocator, mid_table, param_mid, ops, cdr_kind, sample_state);

    // forward index in CDR by param_len if found, and also in case member not known
    is->m_index += param_len;
  }

  /* skip all PLM-memberid pairs */
  while (ops[0] != DDS_OP_RTS)
    ops += 2;

  return ops;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_read_xcdr2_pl (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  /* read DHEADER */
  uint32_t pl_sz = dds_is_get4 (is), pl_offs = is->m_index;
  while (is->m_index - pl_offs < pl_sz)
  {
    /* read EMHEADER and next_int */
    uint32_t em_hdr = dds_is_get4 (is);
    uint32_t lc = EMHEADER_LENGTH_CODE (em_hdr), m_id = EMHEADER_MEMBERID (em_hdr), msz;
    switch (lc)
    {
      case LENGTH_CODE_1B: case LENGTH_CODE_2B: case LENGTH_CODE_4B: case LENGTH_CODE_8B:
        msz = 1u << lc;
        break;
      case LENGTH_CODE_NEXTINT:
        /* read NEXTINT */
        msz = dds_is_get4 (is);
        break;
      case LENGTH_CODE_ALSO_NEXTINT: case LENGTH_CODE_ALSO_NEXTINT4: case LENGTH_CODE_ALSO_NEXTINT8:
        /* length is part of serialized data */
        msz = dds_is_peek4 (is);
        if (lc > LENGTH_CODE_ALSO_NEXTINT)
          msz <<= (lc - 4);
        break;
      default:
        abort ();
        break;
    }

    /* next field starts here (length embedded in member does not include it's own 4 bytes): */
    const uint32_t next_off = is->m_index + msz + ((lc >= LENGTH_CODE_ALSO_NEXTINT) ? 4 : 0);
    dds_istream_t is1 = *is;
    is1.m_size = next_off;

    /* find member and deserialize */
    if (dds_stream_read_pl_member (&is1, data, allocator, mid_table, m_id, ops, cdr_kind, sample_state))
      assert (next_off == is1.m_index);
    is->m_index = next_off;
  }

  /* skip all PLM-memberid pairs */
  while (ops[0] != DDS_OP_RTS)
    ops += 2;

  return ops;
}

static const uint32_t *dds_stream_read_plc (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state, enum cdr_member_scope scope)
{
  if (op_is_union_adr (*ops))
  {
    if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (*ops, scope))
      return dds_stream_skip_adr_insns (*ops, ops);
    return dds_stream_read_uni (is, data + ops[1], data, allocator, mid_table, ops, *ops, true, cdr_kind, sample_state);
  }

  /* Full samples can omit members. A key contains every selected member,
     including zero-width parameters, and must leave non-key fields alone. */
  if (cdr_kind == CDR_KIND_DATA)
  {
    dds_stream_skip_pl_memberlist_insns_default (data, allocator, mid_table, ops, sample_state);
    sample_state = SAMPLE_DATA_INITIALIZED;
  }
  if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return dds_stream_read_xcdr2_pl (is, data, allocator, mid_table, ops, cdr_kind, sample_state);
  else
    return dds_stream_read_xcdr1_pl (is, data, allocator, mid_table, ops, cdr_kind, sample_state);
}

static const uint32_t *dds_stream_read_impl (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind, enum sample_data_state sample_state)
{
  if (cdr_kind == CDR_KIND_KEYHASH)
  {
    ops = keyhash_union_body (ops);
    const struct dds_cdrstream_keyholder_layout *layout = keyholder_layout (mid_table, ops);
    if (layout != NULL)
    {
      for (uint32_t i = 0; i < layout->n; i++)
      {
        const struct keyholder_member *m = &layout->members[i];
        const uint32_t *next = dds_stream_read_adr (*m->op, is, data + m->base_offset, allocator, mid_table, m->op, CDR_FIELDS, cdr_kind, sample_state);
        assert (next == dds_stream_skip_adr_insns (*m->op, m->op));
        (void) next;
      }
      return layout->end;
    }
  }
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_read_adr (insn, is, data, allocator, mid_table, ops, scope, cdr_kind, sample_state);
        break;
      case DDS_SOP_JSR:
        (void) dds_stream_read_impl (is, data, allocator, mid_table, ops + DDS_OP_JUMP (insn), scope, cdr_kind, sample_state);
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC: {
        dds_istream_t is1 = *is;
        if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
        {
          uint32_t delimited_sz = dds_is_get4 (is);
          is1.m_size = is->m_index + delimited_sz;
          is1.m_index = is->m_index;

          is->m_index += delimited_sz;
        }
        ops = dds_stream_read_delimited (&is1, data, allocator, mid_table, ops, cdr_kind, sample_state, delimited_scope (scope));
        if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
          is->m_index = is1.m_index;
        break;
      }
      case DDS_SOP_PLC:
        ops = dds_stream_read_plc (is, data, allocator, mid_table, ops + 1, cdr_kind, sample_state, scope);
        break;
    }
  }
  return ops;
}

const uint32_t *dds_stream_read (dds_istream_t *is, char * restrict data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops)
{
  return dds_stream_read_impl (is, data, allocator, &static_empty_mid_table, ops, CDR_FIELDS, CDR_KIND_DATA, SAMPLE_DATA_INITIALIZED);
}

/*******************************************************************************************
 **
 **  Validation and conversion to native endian.
 **
 *******************************************************************************************/

static inline void normalize_error_int (void) { }
static inline bool normalize_error_bool (void) { normalize_error_int (); return false; }
static inline enum dds_stream_normalize_result normalize_error (void) { normalize_error_int (); return DDS_STREAM_NORMALIZE_ERROR; }
static inline enum dds_stream_normalize_result normalize_success (void) { return DDS_STREAM_NORMALIZE_SUCCESS; }
static inline enum dds_stream_normalize_result normalize_discard (void) { return DDS_STREAM_NORMALIZE_DISCARD; }

static enum dds_stream_normalize_result normalize_recursion_error (struct normalize_state const * const st)
{
#ifndef NDEBUG
  //printf ("%"PRIuPTR"\n", (uintptr_t) st->stack_witness - (uintptr_t) st);
#endif
  (void) st;
  normalize_error_int ();
  return DDS_STREAM_NORMALIZE_ERROR;
}

static inline enum dds_stream_normalize_result normalize_from_tryconstruct (enum tryconstruct tc)
{
  switch (tc)
  {
    case TC_REJECT:
      return normalize_error ();
    case TC_DISCARD:
      return normalize_discard ();
    case TC_TRIM: case TC_USE_DEFAULT:
      return normalize_success ();
  }
  assert (0);
  return DDS_STREAM_NORMALIZE_ERROR;
}

/* Limit the size of the input buffer so we don't need to worry about adding
   padding and a primitive type overflowing our offset */
#define CDR_SIZE_MAX ((uint32_t) 0xfffffff0)

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool check_align_prim (struct normalize_state const * const st, uint32_t * const off, uint32_t c_lg2)
{
  const uint32_t a_lg2 = (c_lg2 < st->max_align_lg2) ? c_lg2 : st->max_align_lg2;
  const uint32_t a = 1u << a_lg2;
  assert (c_lg2 <= 4);
  const uint32_t c = 1u << c_lg2;
  assert (st->size <= CDR_SIZE_MAX);
  assert (*off <= st->size);
  const uint32_t off1 = (*off + a - 1) & ~(a - 1);
  assert (*off <= off1 && off1 <= CDR_SIZE_MAX);
  if (st->size < off1 + c)
    return false;
  /* Received key-only samples can serve directly as the instance-map key. */
  if (off1 != *off && st->cdr_kind == CDR_KIND_KEY)
    memset (st->data + *off, 0, off1 - *off);
  *off = off1;
  return true;
}

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool check_align_prim_many (struct normalize_state const * const st, uint32_t * const off, uint32_t c_lg2, uint32_t n)
{
  assert (n > 0);
  if (!check_align_prim (st, off, c_lg2))
    return false;
  if (((st->size - *off) >> c_lg2) < n)
    return false;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool normalize_uint8 (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (*off == st->size)
    return normalize_error_bool ();
  (*off)++;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool normalize_uint16 (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (!check_align_prim (st, off, 1))
    return normalize_error_bool ();
  if (st->bswap)
    *((uint16_t *) (st->data + *off)) = ddsrt_bswap2u (*((uint16_t *) (st->data + *off)));
  (*off) += 2;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool normalize_uint32 (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (!check_align_prim (st, off, 2))
    return normalize_error_bool ();
  if (st->bswap)
    *((uint32_t *) (st->data + *off)) = ddsrt_bswap4u (*((uint32_t *) (st->data + *off)));
  (*off) += 4;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool normalize_uint64 (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (!check_align_prim (st, off, 3))
    return normalize_error_bool ();
  if (st->bswap)
  {
    uint32_t x = ddsrt_bswap4u (* (uint32_t *) (st->data + *off));
    *((uint32_t *) (st->data + *off)) = ddsrt_bswap4u (* ((uint32_t *) (st->data + *off) + 1));
    *((uint32_t *) (st->data + *off) + 1) = x;
  }
  (*off) += 8;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool normalize_uint128 (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (!check_align_prim (st, off, 4))
    return false;
  if (st->bswap)
  {
    uint32_t w = ddsrt_bswap4u (* (uint32_t *) (st->data + *off));
    uint32_t x = ddsrt_bswap4u (* (uint32_t *) (st->data + *off + 4));
    uint32_t y = ddsrt_bswap4u (* (uint32_t *) (st->data + *off + 8));
    uint32_t z = ddsrt_bswap4u (* (uint32_t *) (st->data + *off + 12));
    *((uint32_t *) (st->data + *off)) = z;
    *((uint32_t *) (st->data + *off + 4)) = y;
    *((uint32_t *) (st->data + *off + 8)) = x;
    *((uint32_t *) (st->data + *off + 12)) = w;
  }
  (*off) += 16;
  return true;
}

ddsrt_nonnull_all
static bool normalize_bool (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (*off == st->size)
    return normalize_error_bool ();
  uint8_t b = *((uint8_t *) (st->data + *off));
  if (b > 1) // correct the representation of true
    *((uint8_t *) (st->data + *off)) = 1;
  (*off)++;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool read_and_normalize_bool (struct normalize_state const * const st, uint32_t * restrict const off, bool * restrict const val)
{
  if (*off == st->size)
    return normalize_error_bool ();
  uint8_t b = *((uint8_t *) (st->data + *off));
  if (b > 1) // correct the representation of true
    *((uint8_t *) (st->data + *off)) = 1;
  *val = b;
  (*off)++;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline bool read_and_normalize_uint8 (struct normalize_state const * const st, uint32_t * restrict const off, uint8_t * restrict const val)
{
  if (!check_align_prim (st, off, 0))
    return false;
  *val = *((uint8_t *) (st->data + *off));
  (*off)++;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline bool read_and_normalize_uint16 (struct normalize_state const * const st, uint32_t * restrict const off, uint16_t * restrict const val)
{
  if (!check_align_prim (st, off, 1))
    return false;
  if (st->bswap)
    *((uint16_t *) (st->data + *off)) = ddsrt_bswap2u (*((uint16_t *) (st->data + *off)));
  *val = *((uint16_t *) (st->data + *off));
  (*off) += 2;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline bool read_and_normalize_uint32 (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t * restrict const val)
{
  if (!check_align_prim (st, off, 2))
    return false;
  if (st->bswap)
    *((uint32_t *) (st->data + *off)) = ddsrt_bswap4u (*((uint32_t *) (st->data + *off)));
  *val = *((uint32_t *) (st->data + *off));
  (*off) += 4;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline bool read_and_normalize_uint64 (struct normalize_state const * const st, uint32_t * restrict const off, uint64_t * restrict const val)
{
  if (!check_align_prim (st, off, 3))
    return false;
  union { uint32_t u32[2]; uint64_t u64; } u;
  u.u32[0] = * (uint32_t *) (st->data + *off);
  u.u32[1] = * ((uint32_t *) (st->data + *off) + 1);
  if (st->bswap)
  {
    u.u64 = ddsrt_bswap8u (u.u64);
    *((uint32_t *) (st->data + *off)) = u.u32[0];
    *((uint32_t *) (st->data + *off) + 1) = u.u32[1];
  }
  *val = u.u64;
  (*off) += 8;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool peek_and_normalize_uint32 (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t * restrict const val)
{
  if (!check_align_prim (st, off, 2))
    return false;
  if (st->bswap)
    *val = ddsrt_bswap4u (*((uint32_t *) (st->data + *off)));
  else
    *val = *((uint32_t *) (st->data + *off));
  return true;
}

static bool uint32_set_contains (const uint32_t *xs, uint32_t n, uint32_t x)
{
  uint32_t a = 0, b = n;
  while (a < b)
  {
    const uint32_t m = a + (b - a) / 2;
    const uint32_t y = xs[m];
    if (y < x)
      a = m + 1;
    else
      b = m;
  }
  return a < n && xs[a] == x;
}

static bool dds_stream_enum_value_set (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, const uint32_t max, const struct dds_cdrstream_desc_enum_value_set **set)
{
  *set = NULL;
  if (max != UINT32_MAX || mid_table->enum_value_sets == NULL)
    return true;
  if (mid_table->table == NULL || mid_table->op0 == NULL)
    return false;
  struct dds_cdrstream_desc_mid tmpl = { .adr_offs = (uint32_t) (op - mid_table->op0) };
  const struct dds_cdrstream_desc_mid *m = ddsrt_hh_lookup (mid_table->table, &tmpl);
  if (m == NULL || m->enum_value_set == NULL)
    return false;
  *set = m->enum_value_set;
  return true;
}

static enum dds_stream_normalize_result normalize_enum_value_set (struct normalize_state const * const st, const uint32_t *op, const uint32_t max, const struct dds_cdrstream_desc_enum_value_set **set)
{
  return dds_stream_enum_value_set (st->mid_table, op, max, set) ? normalize_success () : normalize_error ();
}

static uint32_t dds_stream_enum_default_value (const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, const uint32_t max)
{
  if (!mid_table->has_special_defaults)
    return 0;
  const struct dds_cdrstream_desc_enum_value_set *set;
  if (!dds_stream_enum_value_set (mid_table, op, max, &set))
    abort ();
  return set ? set->default_value : 0;
}

static bool dds_stream_enum_value_valid (const struct dds_cdrstream_desc_enum_value_set *set, const uint32_t max, const uint32_t val)
{
  /* val is already the unsigned holder image. This keeps enum discriminator
     selection independent of signed extension for 8/16-bit enum holders. */
  if (set == NULL)
    return val <= max;
  if (val > set->max)
    return false;
  return uint32_set_contains (set->values, set->nvalues, val);
}

static uint32_t dds_stream_enum_value_image (const uint32_t *op, uint32_t val)
{
  switch (DDS_OP_TYPE_SZ (*op))
  {
    case 1: return (uint8_t) val;
    case 2: return (uint16_t) val;
    case 4: return val;
    default: abort ();
  }
}

static uint32_t dds_stream_enum_value_from_image (const uint32_t *op, uint32_t image)
{
  /* CDR carries the unsigned holder image. Application memory stores the
     semantic signed Int32 value, so narrow images with the sign bit set become
     their signed enum literal value after validation/normalization. */
  switch (DDS_OP_TYPE_SZ (*op))
  {
    case 1: return (uint32_t) (int32_t) (int8_t) (uint8_t) image;
    case 2: return (uint32_t) (int32_t) (int16_t) (uint16_t) image;
    case 4: return image;
    default: abort ();
  }
}

static bool dds_stream_enum_value_image_from_memory (const uint32_t *op, uint32_t val, uint32_t *image)
{
  /* Application memory stores the semantic signed Int32 enum value. Validate
     that it is canonical for the CDR holder before comparing holder images, so
     e.g. semantic -1 (0xffffffff) is accepted but invalid +255 is not an alias
     for an 8-bit enum literal with holder image 0xff. */
  const int32_t s_val = (int32_t) val;
  switch (DDS_OP_TYPE_SZ (*op))
  {
    case 1:
      if (s_val < INT8_MIN || s_val > INT8_MAX)
        return false;
      *image = (uint8_t) val;
      return true;
    case 2:
      if (s_val < INT16_MIN || s_val > INT16_MAX)
        return false;
      *image = (uint16_t) val;
      return true;
    case 4:
      *image = val;
      return true;
    default:
      abort ();
  }
}

static void normalize_store_uint_value (unsigned char * restrict const data, const uint32_t sz, const uint64_t val)
{
  switch (sz)
  {
    case 1:
      *((uint8_t *) data) = (uint8_t) val;
      break;
    case 2:
      *((uint16_t *) data) = (uint16_t) val;
      break;
    case 4:
      *((uint32_t *) data) = (uint32_t) val;
      break;
    case 8:
      *((uint64_t *) data) = val;
      break;
    default:
      abort ();
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result read_normalize_enum_tryconstruct (struct normalize_state const * const st, const uint32_t *op, const uint32_t insn, const uint32_t max, unsigned char * restrict const post_data, const bool for_subtype, uint32_t * const val)
{
  const struct dds_cdrstream_desc_enum_value_set *set;
  enum dds_stream_normalize_result res;
  if ((res = normalize_enum_value_set (st, op, max, &set)) != DDS_STREAM_NORMALIZE_SUCCESS)
    return res;
  if (dds_stream_enum_value_valid (set, max, *val))
    return normalize_success ();
  // note: can't use normalize_from_tryconstruct becasue we're also reading the value
  switch (tryconstruct_mode (insn, for_subtype))
  {
    case TC_REJECT:
      break;
    case TC_DISCARD:
      return normalize_discard ();
    case TC_TRIM: case TC_USE_DEFAULT: {
      const uint32_t sz = DDS_OP_TYPE_SZ (insn);
      const uint32_t default_value = set ? set->default_value : 0;
      normalize_store_uint_value (post_data - sz, sz, default_value);
      *val = dds_stream_enum_value_image (op, default_value);
      return normalize_success ();
    }
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result read_normalize_enum (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t *op, const uint32_t max, const bool for_subtype, uint32_t * restrict const val)
{
  const uint32_t insn = *op;
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1: {
      uint8_t val8;
      if (!read_and_normalize_uint8 (st, off, &val8))
        return normalize_error ();
      *val = val8;
      break;
    }
    case 2: {
      uint16_t val16;
      if (!read_and_normalize_uint16 (st, off, &val16))
        return normalize_error ();
      *val = val16;
      break;
    }
    case 4: {
      uint32_t val32;
      if (!read_and_normalize_uint32 (st, off, &val32))
        return normalize_error ();
      *val = val32;
      break;
    }
    default:
      assert (0);
      return normalize_error ();
  }
  return read_normalize_enum_tryconstruct (st, op, insn, max, st->data + *off, for_subtype, val);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_enum (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t *op, const uint32_t max, const bool for_subtype)
{
  uint32_t val;
  return read_normalize_enum (st, off, op, max, for_subtype, &val);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result read_normalize_bitmask_tryconstruct (const uint32_t insn, const uint64_t bits, unsigned char * restrict const post_data, const bool for_subtype, uint64_t * const val)
{
  if (bitmask_value_valid (*val, bits))
    return normalize_success ();
  // note: can't use normalize_from_tryconstruct becasue we're also reading the value
  switch (tryconstruct_mode (insn, for_subtype))
  {
    case TC_REJECT:
      break;
    case TC_DISCARD:
      return normalize_discard ();
    case TC_TRIM: case TC_USE_DEFAULT: {
      const uint32_t sz = DDS_OP_TYPE_SZ (insn);
      normalize_store_uint_value (post_data - sz, sz, 0);
      *val = 0;
      return normalize_success ();
    }
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result read_normalize_bitmask (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t *op, const uint64_t bits, const bool for_subtype, uint64_t * restrict const val)
{
  const uint32_t insn = *op;
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1: {
      uint8_t val8;
      if (!read_and_normalize_uint8 (st, off, &val8))
        return normalize_error ();
      *val = val8;
      break;
    }
    case 2: {
      uint16_t val16;
      if (!read_and_normalize_uint16 (st, off, &val16))
        return normalize_error ();
      *val = val16;
      break;
    }
    case 4: {
      uint32_t val32;
      if (!read_and_normalize_uint32 (st, off, &val32))
        return normalize_error ();
      *val = val32;
      break;
    }
    case 8: {
      uint64_t val64;
      if (!read_and_normalize_uint64 (st, off, &val64))
        return normalize_error ();
      *val = val64;
      break;
    }
    default:
      assert (0);
      return normalize_error ();
  }
  return read_normalize_bitmask_tryconstruct (insn, bits, st->data + *off, for_subtype, val);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_bitmask (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t *op, const uint64_t bits, const bool for_subtype)
{
  uint64_t val;
  return read_normalize_bitmask (st, off, op, bits, for_subtype, &val);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_string (struct normalize_state const * const st, uint32_t * restrict const off, const size_t maxsz, const enum tryconstruct tc)
{
  // maxsz = character count, includes terminating '\0' that is in-memory and on the wire
  uint32_t sz;
  if (!read_and_normalize_uint32 (st, off, &sz))
    return normalize_error ();
  if (sz == 0 || st->size - *off < sz)
    return normalize_error ();
  if (st->data[*off + sz - 1] != 0)
    return normalize_error ();
  if (sz > maxsz)
  {
    switch (tc)
    {
      case TC_REJECT:
        return normalize_error ();
      case TC_DISCARD:
        return normalize_discard ();
      case TC_TRIM:
        // Patch contents, but leave length untouched: else we need to move
        // the remainder of the CDR forward
        st->data[*off + maxsz - 1] = 0;
        break;
      case TC_USE_DEFAULT:
        // Patch contents, but leave length untouched: else we need to move
        // the remainder of the CDR forward
        st->data[*off] = 0;
        break;
    }
  }
  *off += sz;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static inline bool normalize_wchar (struct normalize_state const * const st, uint32_t * restrict const off)
{
  if (!check_align_prim (st, off, 1))
    return false;
  if (st->bswap)
    *((uint16_t *) (st->data + *off)) = ddsrt_bswap2u (*((uint16_t *) (st->data + *off)));
  const uint16_t val = *((uint16_t *) (st->data + *off));
  // surrogates are disallowed
  if (val >= 0xd800 && val < 0xe000)
    return false;
  (*off) += 2;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_wstring (struct normalize_state const * const st, uint32_t * restrict const off, const size_t maxsz, const enum tryconstruct tc)
{
  // maxsz = character count, includes terminating L'\0' that is in-memory
  // CDR stream contains number of bytes (so must be even), excluding termating L'\0'
  // taking the maximum allowed count on the wire as number uint16_t, not as number of code points (which may
  // be lower if there are surrogate pairs in the input)
  uint32_t sz;
  assert (maxsz > 0);
  if (!read_and_normalize_uint32 (st, off, &sz))
    return normalize_error ();
  if ((sz % 2) != 0 || st->size - *off < sz)
    return normalize_error ();
  // even, fits in input
  dds_stream_maybe_swap16 (st, off, sz / 2);
  // verify surrogate pairs are used correctly
  {
    const uint16_t *str = (const uint16_t *) (st->data + *off);
    const uint32_t len = sz / 2;
    uint32_t i = 0;
    while (i < len)
    {
      if (str[i] < 0xd800 || str[i] >= 0xe000) {
        i++;
      } else if (str[i] >= 0xd800 && str[i] < 0xdc00) {
        // first half of surrogate pair, must have second half
        i++;
        if (i == len || str[i] < 0xdc00 || str[i] > 0xdfff)
          return normalize_error ();
        i++;
      } else {
        // second half without first half
        return normalize_error ();
      }
    }
  }
  if (sz / 2 > maxsz - 1)
  {
    switch (tc)
    {
      case TC_REJECT:
        return normalize_error ();
      case TC_DISCARD:
        return normalize_discard ();
      case TC_TRIM:
        // Patch contents, but leave length untouched: else we need to move
        // the remainder of the CDR forward
        st->data[*off + 2 * (maxsz - 1)] = 0;
        st->data[*off + 2 * (maxsz - 1) + 1] = 0;
        break;
      case TC_USE_DEFAULT:
        // Patch contents, but leave length untouched: else we need to move
        // the remainder of the CDR forward
        st->data[*off] = 0;
        st->data[*off + 1] = 0;
        break;
    }
  }
  *off += sz;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_boolarray (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t num)
{
  if (!check_align_prim_many (st, off, 0, num))
    return normalize_error ();
  uint8_t * const xs = (uint8_t *) (st->data + *off);
  for (uint32_t i = 0; i < num; i++)
    if (xs[i] > 1)
      xs[i] = 1;
  *off += num;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_primarray (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t num, const enum dds_stream_typecode type)
{
  switch (type)
  {
    case DDS_SOP_VAL_1BY:
      if (!check_align_prim_many (st, off, 0, num))
        return normalize_error ();
      *off += num;
      return normalize_success ();
    case DDS_SOP_VAL_2BY:
      if (!check_align_prim_many (st, off, 1, num))
        return normalize_error ();
      dds_stream_maybe_swap16 (st, off, num);
      *off += 2 * num;
      return normalize_success ();
    case DDS_SOP_VAL_4BY:
      if (!check_align_prim_many (st, off, 2, num))
        return normalize_error ();
      dds_stream_maybe_swap32 (st, off, num);
      *off += 4 * num;
      return normalize_success ();
    case DDS_SOP_VAL_8BY:
      if (!check_align_prim_many (st, off, 3, num))
        return normalize_error ();
      dds_stream_maybe_swap64 (st, off, num);
      *off += 8 * num;
      return normalize_success ();
    case DDS_SOP_VAL_16BY:
      if (!check_align_prim_many (st, off, 4, num))
        return normalize_error ();
      dds_stream_maybe_swap128 (st, off, num);
      *off += 16 * num;
      return normalize_success ();
    default:
      abort ();
      break;
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_enumarray (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t *op, const uint32_t enum_sz, const uint32_t num, const uint32_t max, const enum tryconstruct tc)
{
  const struct dds_cdrstream_desc_enum_value_set *set;
  enum dds_stream_normalize_result res;
  if ((res = normalize_enum_value_set (st, op, max, &set)) != DDS_STREAM_NORMALIZE_SUCCESS)
    return res;
  const uint32_t default_value = set ? set->default_value : 0;
  switch (enum_sz)
  {
    case 1: {
      if (!check_align_prim_many (st, off, 0, num))
        return normalize_error ();
      uint8_t * const xs = (uint8_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!dds_stream_enum_value_valid (set, max, xs[i])) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = (uint8_t) default_value;
        }
      }
      *off += num;
      break;
    }
    case 2: {
      if (!check_align_prim_many (st, off, 1, num))
        return normalize_error ();
      dds_stream_maybe_swap16 (st, off, num);
      uint16_t * const xs = (uint16_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!dds_stream_enum_value_valid (set, max, xs[i])) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = (uint16_t) default_value;
        }
      }
      *off += 2 * num;
      break;
    }
    case 4: {
      if (!check_align_prim_many (st, off, 2, num))
        return normalize_error ();
      dds_stream_maybe_swap32 (st, off, num);
      uint32_t * const xs = (uint32_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!dds_stream_enum_value_valid (set, max, xs[i])) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = default_value;
        }
      }
      *off += 4 * num;
      break;
    }
    default:
      return normalize_error ();
  }
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_bitmaskarray (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t bitmask_sz, const uint32_t num, const uint64_t bits, const enum tryconstruct tc)
{
  switch (bitmask_sz)
  {
    case 1: {
      if (!check_align_prim_many (st, off, 0, num))
        return normalize_error ();
      uint8_t * const xs = (uint8_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!bitmask_value_valid (xs[i], bits)) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = 0;
        }
      }
      *off += num;
      break;
    }
    case 2: {
      if (!check_align_prim_many (st, off, 1, num))
        return normalize_error ();
      dds_stream_maybe_swap16 (st, off, num);
      uint16_t * const xs = (uint16_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!bitmask_value_valid (xs[i], bits)) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = 0;
        }
      }
      *off += 2 * num;
      break;
    }
    case 4: {
      if (!check_align_prim_many (st, off, 2, num))
        return normalize_error ();
      dds_stream_maybe_swap32 (st, off, num);
      uint32_t * const xs = (uint32_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++) {
        if (!bitmask_value_valid (xs[i], bits)) {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[i] = 0;
        }
      }
      *off += 4 * num;
      break;
    }
    case 8: {
      if (!check_align_prim_many (st, off, 3, num))
        return normalize_error ();
      dds_stream_maybe_swap64 (st, off, num);
      uint32_t * const xs = (uint32_t *) (st->data + *off);
      for (uint32_t i = 0; i < num; i++)
      {
#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN
        const uint64_t val = bitmask_bits_hl (xs[2*i+1], xs[2*i]);
#else
        const uint64_t val = bitmask_bits_hl (xs[2*i], xs[2*i+1]);
#endif
        if (!bitmask_value_valid (val, bits))
        {
          if (tc == TC_REJECT || tc == TC_DISCARD)
            return normalize_from_tryconstruct (tc);
          else
            xs[2*i] = xs[2*i+1] = 0;
        }
      }
      *off += 8 * num;
      break;
    }
  }
  return normalize_success ();
}

static struct normalize_state offset_and_shorten_normalize_state (struct normalize_state const * const st, uint32_t off, uint32_t sz)
{
  assert (off <= st->size);
  assert (sz <= st->size - off);
  struct normalize_state x = *st;
  x.data += off;
  x.size = sz;
  return x;
}

static struct normalize_state shorten_normalize_state (struct normalize_state const * const st, uint32_t sz)
{
  assert (sz <= st->size);
  struct normalize_state x = *st;
  x.size = sz;
  return x;
}

static struct normalize_state nested_normalize_state (struct normalize_state const * const st)
{
  assert (st->depth < NORMALIZE_MAX_DEPTH);
  struct normalize_state x = *st;
  x.depth++;
  return x;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool read_and_normalize_collection_dheader (struct normalize_state const * restrict const st, uint32_t * restrict const off, const enum dds_stream_typecode subtype, struct normalize_state * restrict const st1)
{
  if (is_dheader_needed (subtype, st->xcdr_version))
  {
    uint32_t size1;
    if (!read_and_normalize_uint32 (st, off, &size1))
      return normalize_error_bool ();
    if (size1 > st->size - *off)
      return normalize_error_bool ();
    *st1 = shorten_normalize_state (st, size1 + *off);
    st1->dheader = true;
    return true;
  }
  else
  {
    *st1 = *st;
    st1->dheader = false;
    return true;
  }
}

#define NORMALIZE_SEQ_ARR_BODY_X0 1u
#define NORMALIZE_SEQ_ARR_BODY_X1 2u

/* Sequences supply their own element-size counter. Arrays leave the counter
   of any enclosing sequence in place for nested external members. */
ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2, 3))
static enum dds_stream_normalize_result normalize_seq_arr_body (struct normalize_state * const st1, uint32_t * restrict const off, uint32_t const * * const ops, const uint32_t num, const uint32_t flags, uint32_t * const native_size)
{
  enum dds_stream_normalize_result res;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (**ops);
  const uint32_t x0 = (flags & NORMALIZE_SEQ_ARR_BODY_X0) ? 1 : 0;
  const uint32_t x1 = (flags & NORMALIZE_SEQ_ARR_BODY_X1) ? 1 : 0;
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN:
      *ops += 2 + x0;
      if ((res = normalize_boolarray (st1, off, num)) != DDS_STREAM_NORMALIZE_SUCCESS)
        return res;
      break;
    case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
      *ops += 2 + x0;
      if ((res = normalize_primarray (st1, off, num, subtype)) != DDS_STREAM_NORMALIZE_SUCCESS)
        return res;
      break;
    case DDS_SOP_VAL_ENU: {
      const enum tryconstruct tc = tryconstruct_mode (**ops, true);
      const uint32_t *enum_op = *ops;
      const uint32_t sz = DDS_OP_TYPE_SZ (**ops);
      const uint32_t max = (*ops)[2 + x0];
      if (num > UINT32_MAX / sizeof (uint32_t))
        return normalize_error ();
      *ops += 3 + x0;
      if ((res = normalize_enumarray (st1, off, enum_op, sz, num, max, tc)) != DDS_STREAM_NORMALIZE_SUCCESS)
        return res;
      break;
    }
    case DDS_SOP_VAL_BMK: {
      const enum tryconstruct tc = tryconstruct_mode (**ops, true);
      const uint32_t sz = DDS_OP_TYPE_SZ (**ops);
      const uint64_t bits = bitmask_bits_hl ((*ops)[2 + x0], (*ops)[3 + x0]);
      *ops += 4 + x0;
      if ((res = normalize_bitmaskarray (st1, off, sz, num, bits, tc)) != DDS_STREAM_NORMALIZE_SUCCESS)
        return res;
      break;
    }
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST: {
      // Note: tc is meaningless for unbounded string
      const enum tryconstruct tc = tryconstruct_mode (**ops, true);
      size_t maxsz;
      if (subtype == DDS_SOP_VAL_STR)
      {
        if (num > UINT32_MAX / sizeof (char *))
          return normalize_error ();
        maxsz = SIZE_MAX;
      }
      else if (num > UINT32_MAX / (*ops)[2 + x0 + x1])
        return normalize_error ();
      else
        maxsz = (*ops)[2 + x0 + x1];
      *ops += ((subtype == DDS_SOP_VAL_STR) ? 2 : (3 + x1)) + x0;
      for (uint32_t i = 0; i < num; i++)
        if ((res = normalize_string (st1, off, maxsz, tc)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
      break;
    }
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: {
      // Note: tc is meaningless for unbounded string
      const enum tryconstruct tc = tryconstruct_mode (**ops, true);
      size_t maxsz;
      if (subtype == DDS_SOP_VAL_WSTR)
      {
        if (num > UINT32_MAX / sizeof (wchar_t *))
          return normalize_error ();
        maxsz = SIZE_MAX;
      }
      else if (num > (UINT32_MAX / sizeof (wchar_t)) / (*ops)[2 + x0 + x1])
        return normalize_error ();
      else
        maxsz = (*ops)[2 + x0 + x1];
      *ops += ((subtype == DDS_SOP_VAL_WSTR) ? 2 : (3 + x1)) + x0;
      for (uint32_t i = 0; i < num; i++)
        if ((res = normalize_wstring (st1, off, maxsz, tc)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
      break;
    }
    case DDS_SOP_VAL_WCHAR: {
      if (num > UINT32_MAX / sizeof (wchar_t))
        return normalize_error ();
      *ops += 2 + x0;
      for (uint32_t i = 0; i < num; i++)
        if (!normalize_wchar (st1, off))
          return normalize_error ();
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR:
    case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t elem_size = native_size ? (*ops)[2 + x0] : 0;
      if (elem_size != 0 && num > UINT32_MAX / elem_size)
        return normalize_error ();
      uint32_t * const budget = native_size ? st1->empty_sequence_budget : NULL;
      if (budget)
      {
        /* Direct KeyHash recovery requires a nonzero per-element budget charge. */
        if (elem_size == 0)
          return normalize_error ();
        st1->sequence_element_size = native_size;
      }
      if (DDS_OP_ADR_JSR ((*ops)[3 + x0 - x1]) <= 0 && st1->depth++ >= NORMALIZE_MAX_DEPTH)
        return normalize_recursion_error (st1);
      uint32_t const * const jsr_ops = *ops + DDS_OP_ADR_JSR ((*ops)[3 + x0 - x1]);
      const uint32_t jmp = DDS_OP_ADR_JMP ((*ops)[3 + x0 - x1]);
      *ops += jmp ? jmp : 4 + x0;
      for (uint32_t i = 0; i < num; i++)
      {
        if (budget)
          *native_size = elem_size;
        const uint32_t start = *off;
        uint32_t const * jsr_ops1 = jsr_ops;
        if ((res = stream_normalize_data_impl (st1, off, &jsr_ops1, key_scope_for_type (subtype))) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        if (*off == start)
        {
          /* Identical elements at an unchanged offset have no more bytes to
             validate. A direct KeyHash can encode any number of these in its
             length word, so also bound their native sequence storage. */
          if (budget)
          {
            const uint32_t size = *native_size;
            if (num > *budget / size)
              return normalize_error ();
            *budget -= num * size;
          }
          break;
        }
      }
      break;
    }
    case DDS_SOP_VAL_EXT:
      *ops = NULL;
      abort (); /* not supported */
      break;
  }
  if (st1->dheader && *off != st1->size)
    return normalize_error ();
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_seq (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  struct normalize_state st1;
  if (!read_and_normalize_collection_dheader (st, off, DDS_OP_SUBTYPE (**ops), &st1))
    return normalize_error ();

  uint32_t num;
  if (!read_and_normalize_uint32 (&st1, off, &num))
    return normalize_error ();
  if (num == 0)
  {
    if (st1.dheader && *off != st1.size)
      return normalize_error ();
    if ((*ops = skip_sequence_insns (*ops)) == NULL)
      return normalize_error ();
    return normalize_success ();
  }

  uint32_t flags = 0;
  if (seq_is_bounded (DDS_OP_TYPE (**ops)))
  {
    flags |= NORMALIZE_SEQ_ARR_BODY_X0;
    const uint32_t bound = (*ops)[2];
    if (num > bound)
    {
      switch (tryconstruct_mode (**ops, false))
      {
        case TC_REJECT:
          return normalize_error ();
        case TC_DISCARD:
          return normalize_discard ();
        case TC_USE_DEFAULT:
        case TC_TRIM:
          break;
      }
    }
  }
  uint32_t native_size;
  return normalize_seq_arr_body (&st1, off, ops, num, flags, &native_size);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_arr (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  struct normalize_state st1;
  if (!read_and_normalize_collection_dheader (st, off, DDS_OP_SUBTYPE (**ops), &st1))
    return normalize_error ();
  const uint32_t num = (*ops)[2];
  const uint32_t flags = NORMALIZE_SEQ_ARR_BODY_X0 | NORMALIZE_SEQ_ARR_BODY_X1;
  return normalize_seq_arr_body (&st1, off, ops, num, flags, NULL);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result read_normalize_uni_disc (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * const ops, uint64_t * restrict val)
{
  switch (DDS_OP_SUBTYPE (*ops))
  {
    case DDS_SOP_VAL_BLN: {
      bool bval;
      if (!read_and_normalize_bool (st, off, &bval))
        return normalize_error ();
      *val = bval;
      return normalize_success ();
    }
    case DDS_SOP_VAL_1BY: {
      uint8_t val8;
      if (!read_and_normalize_uint8 (st, off, &val8))
        return normalize_error ();
      *val = val8;
      return normalize_success ();
    }
    case DDS_SOP_VAL_2BY: {
      uint16_t val16;
      if (!read_and_normalize_uint16 (st, off, &val16))
        return normalize_error ();
      *val = val16;
      return normalize_success ();
    }
    case DDS_SOP_VAL_WCHAR: {
      if (!normalize_wchar (st, off))
        return normalize_error ();
      *val = *((const uint16_t *) (st->data + *off - 2));
      return normalize_success ();
    }
    case DDS_SOP_VAL_4BY: {
      uint32_t val32;
      if (!read_and_normalize_uint32 (st, off, &val32))
        return normalize_error ();
      *val = val32;
      return normalize_success ();
    }
    case DDS_SOP_VAL_8BY: {
      uint64_t val64;
      if (!read_and_normalize_uint64 (st, off, &val64))
        return normalize_error ();
      *val = val64;
      return normalize_success ();
    }
    case DDS_SOP_VAL_ENU: {
      uint32_t val32;
      switch (read_normalize_enum (st, off, ops, ops[4], true, &val32))
      {
        case DDS_STREAM_NORMALIZE_SUCCESS:
          *val = val32;
          return normalize_success ();
        case DDS_STREAM_NORMALIZE_DISCARD:
          return normalize_discard ();
        case DDS_STREAM_NORMALIZE_ERROR:
          return normalize_error ();
      }
      return normalize_error ();
    }
    case DDS_SOP_VAL_BMK: {
      uint64_t val64;
      const uint64_t bits = bitmask_bits_hl (ops[4], ops[5]);
      switch (read_normalize_bitmask (st, off, ops, bits, true, &val64))
      {
        case DDS_STREAM_NORMALIZE_SUCCESS:
          *val = val64;
          return normalize_success ();
        case DDS_STREAM_NORMALIZE_DISCARD:
          return normalize_discard ();
        case DDS_STREAM_NORMALIZE_ERROR:
          return normalize_error ();
      }
      return normalize_error ();
    }
    default:
      abort ();
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_mutable_uni (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops);

ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2))
static enum dds_stream_normalize_result normalize_union_case_value (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * const jeq_op)
{
  if (!jeq_op) {
    // not matching a case label, no body
    return normalize_success ();
  }

  const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
  DDSRT_STATIC_ASSERT (DDS_JEQ_TYPE_MASK == DDS_OP_TYPE_MASK);
  assert (valtype == DDS_OP_TYPE (jeq_op[0]));
  switch (valtype)
  {
    case DDS_SOP_VAL_BLN:
      if (!normalize_bool (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_1BY:
      if (!normalize_uint8 (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_2BY:
      if (!normalize_uint16 (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_4BY:
      if (!normalize_uint32 (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_8BY:
      if (!normalize_uint64 (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_16BY:
      if (!normalize_uint128 (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_WCHAR:
      if (!normalize_wchar (st, off))
        return normalize_error ();
      return normalize_success ();
    case DDS_SOP_VAL_STR:
      return normalize_string (st, off, SIZE_MAX, TC_REJECT);
    case DDS_SOP_VAL_WSTR:
      return normalize_wstring (st, off, SIZE_MAX, TC_REJECT);
    case DDS_SOP_VAL_ENU: {
      const uint32_t max = jeq_op[3];
      return normalize_enum (st, off, jeq_op, max, false);
    }
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR:
    case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU:
    case DDS_SOP_VAL_BMK: {
      if (DDS_OP_ADR_JSR (jeq_op[0]) > 0)
      {
        uint32_t const * jsr_ops = jeq_op + DDS_OP_ADR_JSR (jeq_op[0]);
        return stream_normalize_data_impl (st, off, &jsr_ops, key_scope_for_type (valtype));
      }
      else
      {
        if (st->depth >= NORMALIZE_MAX_DEPTH)
          return normalize_recursion_error (st);
        const struct normalize_state st1 = nested_normalize_state (st);
        uint32_t const * jsr_ops = jeq_op + DDS_OP_ADR_JSR (jeq_op[0]);
        return stream_normalize_data_impl (&st1, off, &jsr_ops, key_scope_for_type (valtype));
      }
    }
    case DDS_SOP_VAL_EXT:
      abort (); /* not supported */
      break;
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_uni (struct normalize_state const *st, uint32_t * restrict const off, uint32_t const * * const ops, bool mutable_union)
{
  struct normalize_state arm;
  if (st->cdr_kind == CDR_KIND_DATA && !st->outside_key && (**ops & DDS_OP_FLAG_KEY))
  {
    /* A keyed discriminator excludes the arm from the topic key. */
    arm = *st;
    arm.outside_key = true;
    st = &arm;
  }
  if (mutable_union)
    return normalize_mutable_uni (st, off, ops);

  uint64_t disc = 0;
  const enum dds_stream_normalize_result discres = read_normalize_uni_disc (st, off, *ops, &disc);
  if (discres != DDS_STREAM_NORMALIZE_SUCCESS)
    return discres;
  uint32_t const * const jeq_op = find_union_case (*ops, disc);
  const bool include_case = union_has_serialized_case (**ops, st->cdr_kind);
  *ops += DDS_OP_ADR_JMP ((*ops)[3]);
  if (!include_case)
    return normalize_success ();
  return normalize_union_case_value (st, off, jeq_op);
}

// Alignment rules madness: XCDR1 serialization of optionals/mutable shifts
// reference position, so int64/float64 alignment is no longer always at
// multiple of 8:
//
//    Member of mutable aggregated type (structure, union), version 1 encoding
//    using short PL encoding when both M.id <= 2^14 and M.value.ssize <= 2^16
//    (24) XCDR[1] << {M : MMEMBER} =
//        XCDR
//        << ALIGN(4)
//        << { FLAG_I + FLAG_M + M.id : UInt16 }
//        << { M.value.ssize : UInt16 }
//        << PUSH( ORIGIN=0 )
//        << { M.value : M.value.type }
//
//    Member of mutable aggregated type (structure, union), version 1 encoding
//    using long PL encoding
//    (25) XCDR[1] << {M : MMEMBER} =
//        XCDR
//        << ALIGN(4)
//        << { FLAG_I + FLAG_M + PID_EXTENDED : UInt16 }
//        << { slength=8 : UInt16 }
//        << { M.id : UInt32 }
//        << { M.value.ssize : UInt32 }
//        << PUSH( ORIGIN=0 )
//        << { M.value : M.value.type }
//
// (with a presumed-missing POP(ORIGIN) at the end of both)

enum normalize_xcdr1_paramheader_result {
  NPHR1_NOT_FOUND,   // unknown memberid, param_length and must_understand set
  NPHR1_NOT_PRESENT, // parameter length = 0, phdr_mid and must_understand set
  NPHR1_PRESENT,     // parameter length != 0, phdr_mid and must_understand set
  NPHR1_LIST_END,    // list-end found; param_length and must_understand undefined
  NPHR1_ERROR        // normalization failed; param_length and must_understand undefined
};

ddsrt_nonnull_all
static enum normalize_xcdr1_paramheader_result stream_read_normalize_xcdr1_paramheader (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t * const param_length, bool * const must_understand, uint32_t * const phdr_mid)
{
  uint16_t phdr, slen;
  uint32_t plen;

  if (!check_align_prim (st, off, 2))
    return NPHR1_ERROR;
  if (!read_and_normalize_uint16 (st, off, &phdr))
    return NPHR1_ERROR;
  if (!read_and_normalize_uint16 (st, off, &slen))
    return NPHR1_ERROR;
  if ((phdr & DDS_XCDR1_PL_SHORT_PID_MASK) == DDS_XCDR1_PL_SHORT_PID_EXTENDED)
  {
    // Extended header

    // Check length and must understand in short param header
    if (slen != DDS_XCDR1_PL_SHORT_PID_EXT_LEN)
      return NPHR1_ERROR;
    // XTypes 1.3 note immediately following table 34:
    //
    // When writing data, implementations of this specification shall set the
    // FLAG_MUST_UNDERSTAND bit as described in Table 34. When reading data,
    // implementations of this specification shall be robust to any setting of
    // the FLAG_MUST_UNDERSTAND bit and accept the parameter nevertheless.
#if 0
    if (!(phdr & DDS_XCDR1_PL_SHORT_FLAG_MU))
      return NPHR1_ERROR;
#endif

    // Read and check the extended parameter ID
    uint32_t pid;
    if (!read_and_normalize_uint32 (st, off, &pid))
      return NPHR1_ERROR;
    *phdr_mid = pid & DDS_XCDR1_PL_LONG_MID_MASK;
    *must_understand = (pid & DDS_XCDR1_PL_LONG_FLAG_MU);

    // Read the extended parameter length
    if (!read_and_normalize_uint32 (st, off, &plen))
      return NPHR1_ERROR;
    *param_length = plen;
    // reject if fewer than plen bytes remain in the input
    if (plen > st->size - *off)
    {
      normalize_error ();
      return NPHR1_ERROR;
    }
  }
  else
  {
    // Short header
    *must_understand = (phdr & DDS_XCDR1_PL_SHORT_FLAG_MU);
    plen = (uint32_t) slen;
    *param_length = plen;
    // reject if fewer than plen bytes remain in the input
    if (plen > st->size - *off)
    {
      normalize_error ();
      return NPHR1_ERROR;
    }

    uint32_t pid = (phdr & DDS_XCDR1_PL_SHORT_PID_MASK);
    if (pid == DDS_XCDR1_PL_SHORT_PID_LIST_END)
      return NPHR1_LIST_END;
    if (pid >= 0x3F04 && pid <= 0x3FFF) // reserved value
      return NPHR1_NOT_FOUND;
    *phdr_mid = pid;
  }

  return plen > 0 ? NPHR1_PRESENT : NPHR1_NOT_PRESENT;
}

ddsrt_nonnull_all
static enum normalize_xcdr1_paramheader_result stream_read_normalize_xcdr1_paramheader_optional (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t * const param_length, bool * const must_understand, const uint32_t * const adr_op)
{
  uint32_t adr_mid, phdr_mid;
  enum normalize_xcdr1_paramheader_result res;
  res = stream_read_normalize_xcdr1_paramheader (st, off, param_length, must_understand, &phdr_mid);
  switch (res)
  {
    case NPHR1_ERROR:
    case NPHR1_LIST_END:
    case NPHR1_NOT_FOUND:
      break;

    case NPHR1_PRESENT:
    case NPHR1_NOT_PRESENT:
      if (!find_member_id (st->mid_table, adr_op, &adr_mid))
        res = NPHR1_NOT_FOUND;
      else if (adr_mid != phdr_mid)
        res = NPHR1_ERROR;
      break;
  }
  return res;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool stream_read_normalize_xcdr2_mmember_header (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t * const m_id, bool * const must_understand, uint32_t * const next_off)
{
  uint32_t em_hdr;
  if (!read_and_normalize_uint32 (st, off, &em_hdr))
    return normalize_error_bool ();
  uint32_t lc = EMHEADER_LENGTH_CODE (em_hdr), msz;
  *m_id = EMHEADER_MEMBERID (em_hdr);
  *must_understand = em_hdr & EMHEADER_FLAG_MUSTUNDERSTAND;
  switch (lc)
  {
    case LENGTH_CODE_1B: case LENGTH_CODE_2B: case LENGTH_CODE_4B: case LENGTH_CODE_8B:
      msz = 1u << lc;
      break;
    case LENGTH_CODE_NEXTINT:
      if (!read_and_normalize_uint32 (st, off, &msz))
        return normalize_error_bool ();
      break;
    case LENGTH_CODE_ALSO_NEXTINT: case LENGTH_CODE_ALSO_NEXTINT4: case LENGTH_CODE_ALSO_NEXTINT8:
      if (!peek_and_normalize_uint32 (st, off, &msz))
        return normalize_error_bool ();
      if (lc > LENGTH_CODE_ALSO_NEXTINT)
      {
        uint32_t shift = lc - 4;
        if (msz > UINT32_MAX >> shift)
          return normalize_error_bool ();
        msz <<= shift;
      }
      if (msz > UINT32_MAX - 4)
        return normalize_error_bool ();
      msz += 4;
      break;
    default:
      abort ();
  }
  if (msz > st->size - *off)
    return normalize_error_bool ();
  *next_off = *off + msz;
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_mutable_uni_xcdr2 (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * const union_ops, uint32_t const * const jeq_next_ops, uint32_t const * * const ops)
{
  uint32_t pl_sz;
  if (!read_and_normalize_uint32 (st, off, &pl_sz))
    return normalize_error ();
  if (pl_sz > st->size - *off)
    return normalize_error ();
  const struct normalize_state st1 = shorten_normalize_state (st, *off + pl_sz);

  uint32_t m_id, next_off;
  bool must_understand;
  if (*off == st1.size || !stream_read_normalize_xcdr2_mmember_header (&st1, off, &m_id, &must_understand, &next_off) || m_id != 0)
    return normalize_error ();

  uint64_t disc = 0;
  const struct normalize_state disc_st = shorten_normalize_state (&st1, next_off);
  enum dds_stream_normalize_result res = read_normalize_uni_disc (&disc_st, off, union_ops, &disc);
  if (res != DDS_STREAM_NORMALIZE_SUCCESS)
    return res;
  if (*off != disc_st.size)
    return normalize_error ();

  uint32_t const * const jeq_op = find_union_case (union_ops, disc);
  if (!union_has_serialized_case (*union_ops, st->cdr_kind))
  {
    if (*off != st1.size)
      return normalize_error ();
    *ops = jeq_next_ops;
    return normalize_success ();
  }
  if (*off == st1.size)
  {
    *ops = jeq_next_ops;
    return normalize_success ();
  }

  if (!stream_read_normalize_xcdr2_mmember_header (&st1, off, &m_id, &must_understand, &next_off))
    return normalize_error ();
  if (m_id == 0)
    return normalize_error ();
  const struct normalize_state member_st = shorten_normalize_state (&st1, next_off);
  if (jeq_op)
  {
    /* The discriminator selects the local branch.  Until the writer type is
       available here, the selected member id is treated as writer metadata. */
    res = normalize_union_case_value (&member_st, off, jeq_op);
    if (res != DDS_STREAM_NORMALIZE_SUCCESS)
      return res;
    if (*off != member_st.size)
      return normalize_error ();
  }
  else
  {
    if (must_understand)
      return normalize_error ();
    *off = member_st.size;
  }
  if (*off != st1.size)
    return normalize_error ();
  *ops = jeq_next_ops;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_mutable_uni_xcdr1 (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * const union_ops, uint32_t const * const jeq_next_ops, uint32_t const * * const ops)
{
  uint32_t param_length = 0, phdr_mid = 0;
  bool must_understand = false;
  switch (stream_read_normalize_xcdr1_paramheader (st, off, &param_length, &must_understand, &phdr_mid))
  {
    case NPHR1_PRESENT:
    case NPHR1_NOT_PRESENT:
      break;
    case NPHR1_ERROR:
    case NPHR1_LIST_END:
    case NPHR1_NOT_FOUND:
      return normalize_error ();
  }
  if (phdr_mid != 0)
    return normalize_error ();

  uint64_t disc = 0;
  uint32_t input_offset = *off;
  uint32_t off1 = 0;
  const struct normalize_state disc_st = offset_and_shorten_normalize_state (st, input_offset, param_length);
  enum dds_stream_normalize_result res = read_normalize_uni_disc (&disc_st, &off1, union_ops, &disc);
  if (res != DDS_STREAM_NORMALIZE_SUCCESS)
    return res;
  if (off1 > param_length)
    return normalize_error ();
  *off += param_length;

  uint32_t const * jeq_op = find_union_case (union_ops, disc);
  if (!union_has_serialized_case (*union_ops, st->cdr_kind))
    jeq_op = NULL;

  param_length = phdr_mid = 0;
  must_understand = false;
  switch (stream_read_normalize_xcdr1_paramheader (st, off, &param_length, &must_understand, &phdr_mid))
  {
    case NPHR1_LIST_END:
      *ops = jeq_next_ops;
      return normalize_success ();
    case NPHR1_ERROR:
      return normalize_error ();
    case NPHR1_NOT_FOUND:
      if (must_understand)
        return normalize_error ();
      *off += param_length;
      break;
    case NPHR1_PRESENT:
    case NPHR1_NOT_PRESENT:
      if (phdr_mid == 0)
        return normalize_error ();
      input_offset = *off;
      if (jeq_op)
      {
        off1 = 0;
        const struct normalize_state member_st = offset_and_shorten_normalize_state (st, input_offset, param_length);
        res = normalize_union_case_value (&member_st, &off1, jeq_op);
        if (res != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        if (off1 > param_length)
          return normalize_error ();
      }
      else if (must_understand)
        return normalize_error ();
      *off += param_length;
      break;
  }

  param_length = phdr_mid = 0;
  must_understand = false;
  if (stream_read_normalize_xcdr1_paramheader (st, off, &param_length, &must_understand, &phdr_mid) != NPHR1_LIST_END)
    return normalize_error ();
  *ops = jeq_next_ops;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result normalize_mutable_uni (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  uint32_t const * const union_ops = *ops;
  uint32_t const * const jeq_next_ops = union_ops + DDS_OP_ADR_JMP (union_ops[3]);
  if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return normalize_mutable_uni_xcdr2 (st, off, union_ops, jeq_next_ops, ops);
  else
    return normalize_mutable_uni_xcdr1 (st, off, union_ops, jeq_next_ops, ops);
}

static enum dds_stream_normalize_result stream_normalize_adr_impl (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  switch (DDS_OP_TYPE (**ops))
  {
    case DDS_SOP_VAL_BLN:
      if (!normalize_bool (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_1BY:
      if (!normalize_uint8 (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_2BY:
      if (!normalize_uint16 (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_4BY:
      if (!normalize_uint32 (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_8BY:
      if (!normalize_uint64 (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_16BY:
      if (!normalize_uint128 (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    case DDS_SOP_VAL_STR:
      *ops += 2;
      return normalize_string (st, off, SIZE_MAX, TC_REJECT);
    case DDS_SOP_VAL_WSTR:
      *ops += 2;
      return normalize_wstring (st, off, SIZE_MAX, TC_REJECT);
    case DDS_SOP_VAL_BST: {
      const enum tryconstruct tc = tryconstruct_mode (**ops, false);
      const uint32_t maxsz = (*ops)[2];
      *ops += 3;
      return normalize_string (st, off, maxsz, tc);
    }
    case DDS_SOP_VAL_BWSTR: {
      const enum tryconstruct tc = tryconstruct_mode (**ops, false);
      const uint32_t maxsz = (*ops)[2];
      *ops += 3;
      return normalize_wstring (st, off, maxsz, tc);
    }
    case DDS_SOP_VAL_WCHAR: {
      if (!normalize_wchar (st, off))
        return normalize_error ();
      *ops += 2;
      return normalize_success ();
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: {
      return normalize_seq (st, off, ops);
    }
    case DDS_SOP_VAL_ARR: {
      return normalize_arr (st, off, ops);
    }
    case DDS_SOP_VAL_UNI: {
      return normalize_uni (st, off, ops, false);
    }
    case DDS_SOP_VAL_ENU: {
      const uint32_t *op = *ops;
      const uint32_t max = (*ops)[2];
      *ops += 3;
      return normalize_enum (st, off, op, max, false);
    }
    case DDS_SOP_VAL_BMK: {
      const uint32_t *op = *ops;
      const uint64_t bits = bitmask_bits_hl ((*ops)[2], (*ops)[3]);
      *ops += 4;
      return normalize_bitmask (st, off, op, bits, false);
    }
    case DDS_SOP_VAL_EXT: {
      const uint32_t jmp = DDS_OP_ADR_JMP ((*ops)[2]);
      if (st->sequence_element_size && op_type_external (**ops))
      {
        /* A zero-width struct key can still allocate its external members.
           Other external values consume wire bytes in XCDR2. */
        const uint32_t sz = get_adr_type_size (**ops, *ops);
        const uint32_t prev = *st->sequence_element_size;
        *st->sequence_element_size = sz > UINT32_MAX - prev ? UINT32_MAX : prev + sz;
      }
      if (DDS_OP_ADR_JSR ((*ops)[2]) > 0)
      {
        const uint32_t *jsr_ops = *ops + DDS_OP_ADR_JSR ((*ops)[2]);
        /* skip DLC instruction for base type, the base type members are not preceded by a DHEADER */
        if (op_type_base (**ops) && op_is_dlc (jsr_ops[0]))
          jsr_ops++;
        *ops += jmp ? jmp : 3;
        return stream_normalize_data_impl (st, off, &jsr_ops, key_scope_for_value (st->cdr_kind, jsr_ops));
      }
      else
      {
        if (st->depth >= NORMALIZE_MAX_DEPTH)
          return normalize_recursion_error (st);
        const struct normalize_state st1 = nested_normalize_state (st);
        const uint32_t *jsr_ops = *ops + DDS_OP_ADR_JSR ((*ops)[2]);
        /* skip DLC instruction for base type, the base type members are not preceded by a DHEADER */
        if (op_type_base (**ops) && op_is_dlc (jsr_ops[0]))
          jsr_ops++;
        *ops += jmp ? jmp : 3;
        return stream_normalize_data_impl (&st1, off, &jsr_ops, key_scope_for_value (st->cdr_kind, jsr_ops));
      }
    }
    case DDS_SOP_VAL_STU: {
      abort (); /* op type STU only supported as subtype */
      break;
    }
  }
  return normalize_error ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_adr (struct normalize_state const *st, uint32_t * restrict const off, uint32_t const * * const ops, const enum cdr_member_scope scope)
{
  const enum dds_stream_typecode type = DDS_OP_TYPE (**ops);
  struct normalize_state ordinary;
  if (st->cdr_kind == CDR_KIND_DATA && !st->outside_key && !(**ops & DDS_OP_FLAG_KEY) &&
      (type == DDS_SOP_VAL_EXT || type == DDS_SOP_VAL_SEQ || type == DDS_SOP_VAL_BSQ || type == DDS_SOP_VAL_ARR))
  {
    /* A shared aggregate can also occur in a key. Its implicit key fields
       impose no presence requirement along this ordinary member path. */
    ordinary = *st;
    ordinary.outside_key = true;
    st = &ordinary;
  }
  if (st->cdr_kind != CDR_KIND_DATA && !member_is_selected_key (**ops, scope))
  {
    *ops = dds_stream_skip_adr_insns (**ops, *ops);
    return *ops != NULL ? normalize_success () : normalize_error ();
  }

  if (!op_type_optional (**ops) || scope == CDR_PL_MEMBER)
  {
    return stream_normalize_adr_impl (st, off, ops);
  }
  else if (st->xcdr_version != DDSI_RTPS_CDR_ENC_VERSION_1)
  {
    bool present = true;
    if (!read_and_normalize_bool (st, off, &present))
      return normalize_error ();
    if (!present)
    {
      *ops = dds_stream_skip_adr_insns (**ops, *ops);
      return *ops != NULL ? normalize_success () : normalize_error ();
    }
    else
      return stream_normalize_adr_impl (st, off, ops);
  }
  else // optional member in xcdr version 1
  {
    uint32_t param_length = 0;
    bool must_understand = false;
    switch (stream_read_normalize_xcdr1_paramheader_optional (st, off, &param_length, &must_understand, *ops))
    {
      case NPHR1_ERROR:
      case NPHR1_LIST_END:
      case NPHR1_NOT_FOUND:
        return normalize_error ();
      case NPHR1_NOT_PRESENT:
        *ops = dds_stream_skip_adr_insns (**ops, *ops);
        break;
      case NPHR1_PRESENT: {
        // see remark on XCDR1 parameter alignment rules above
        const uint32_t input_offset = *off;
        uint32_t off1 = 0;
        enum dds_stream_normalize_result res;
        const struct normalize_state st1 = offset_and_shorten_normalize_state (st, input_offset, param_length);
        if ((res = stream_normalize_adr_impl (&st1, &off1, ops)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        assert (off1 <= param_length);
        // move forward by parameter length, ignoring any extraneous bytes
        *off += param_length;
        break;
      }
    }
    return normalize_success ();
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_delimited_impl (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops, uint32_t delimited_sz, enum cdr_member_scope scope)
{
  enum dds_stream_normalize_result res;

  // can't trust the declared size in the header: certainly it must fit in the remaining bytes
  if (delimited_sz > st->size - *off)
    return normalize_error ();
  // can't trust the payload either: it must not only fit in the remaining bytes in the input,
  // but also in the declared size in the header
  struct normalize_state st1 = shorten_normalize_state (st, *off + delimited_sz);
  assert (st1.size <= st->size);

  const uint32_t *dlc_ops = *ops;
  const uint16_t required_prefix = DDS_OP_DLC_REQUIRED_PREFIX (*dlc_ops);
  const uint32_t *required_end = dlc_ops + required_prefix;
  (*ops)++; /* skip DLC op */
  uint32_t insn;
  /* Matching checks the declared types. The shared prefix allows ordinary data
     to omit trailing fields, so stopping there on the key path would accept an
     incomplete key. Check that the payload contains its implicit key fields. */
  while ((insn = **ops) != DDS_OP_RTS && (st->cdr_kind != CDR_KIND_DATA || *off < st1.size || *ops < required_end ||
         (!st->outside_key && DDS_OP (insn) == DDS_OP_ADR && (insn & DDS_OP_FLAG_KEY))))
  {
    const uint32_t *ops0 = *ops;
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        if ((res = stream_normalize_adr (&st1, off, ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        break;
      case DDS_SOP_JSR: {
        if (DDS_OP_JUMP (insn) <= 0 && st1.depth++ >= NORMALIZE_MAX_DEPTH)
          return normalize_recursion_error (&st1);
        uint32_t const * tmp_ops = *ops + DDS_OP_JUMP (insn);
        if ((res = stream_normalize_data_impl (&st1, off, &tmp_ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        (*ops)++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_DLC: case DDS_SOP_PLC: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
    }
    if (*ops == ops0)
      return normalize_error ();
  }

  if (insn != DDS_OP_RTS)
  {
    if (st->normalize_flags & DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING)
      return normalize_error ();
    if (required_prefix && *ops < required_end)
      return normalize_error ();
    /* skip fields that are not in serialized data for appendable type */
    while ((insn = **ops) != DDS_OP_RTS)
      *ops = dds_stream_skip_adr_insns (insn, *ops);
  }

  // whether we consumed all bytes depends on whether the serialized type is the same as the
  // one we expect, but if the input validation is correct, we cannot have progressed beyond
  // the declared size
  assert (*off <= st1.size);
  *off = st1.size;
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_delimited (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops, enum cdr_member_scope scope)
{
  assert (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2);
  uint32_t delimited_sz;
  if (!read_and_normalize_uint32 (st, off, &delimited_sz))
    return normalize_error ();
  return stream_normalize_delimited_impl (st, off, ops, delimited_sz, scope);
}

enum normalize_pl_member_result {
  NPMR_NOT_FOUND,
  NPMR_FOUND,
  NPMR_DISCARD,
  NPMR_ERROR // found the data, but normalization failed
};

static inline void mutable_member_mask_set (uint32_t mask[MUTABLE_MEMBER_MASK_WORDS], uint32_t slot)
{
  mask[slot / 32] |= 1u << (slot % 32);
}

static inline void mutable_member_mask_clear (uint32_t mask[MUTABLE_MEMBER_MASK_WORDS], uint32_t slot)
{
  mask[slot / 32] &= ~(1u << (slot % 32));
}

static inline bool mutable_member_mask_test (const uint32_t mask[MUTABLE_MEMBER_MASK_WORDS], uint32_t slot)
{
  return (mask[slot / 32] & (1u << (slot % 32))) != 0;
}

static bool mutable_member_mask_nonzero (const uint32_t mask[MUTABLE_MEMBER_MASK_WORDS])
{
  for (uint32_t n = 0; n < MUTABLE_MEMBER_MASK_WORDS; n++)
  {
    if (mask[n] != 0)
      return true;
  }
  return false;
}

static bool mutable_member_is_required (const struct normalize_state *st, uint32_t plm, uint32_t adr)
{
  if ((adr & DDS_OP_FLAG_KEY) && (!st->outside_key || !(DDS_PLM_FLAGS (plm) & DDS_PLM_FLAG_IMPLICIT_KEY)))
    return true;
  return st->cdr_kind == CDR_KIND_DATA && !op_type_optional (adr) &&
    ((adr & DDS_OP_FLAG_MU) || (st->normalize_flags & DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING));
}

static bool dds_stream_pl_required_mask (const struct normalize_state *st, const uint32_t *ops, uint32_t *slot, uint32_t missing[MUTABLE_MEMBER_MASK_WORDS])
{
  uint32_t insn, ops_csr = 0;
  while ((insn = ops[ops_csr]) != DDS_OP_RTS)
  {
    assert (DDS_OP (insn) == DDS_OP_PLM);
    const uint32_t *plm_ops = ops + ops_csr + DDS_OP_ADR_PLM (insn);
    if (DDS_PLM_FLAGS (insn) & DDS_OP_FLAG_BASE)
    {
      assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
      if (!dds_stream_pl_required_mask (st, plm_ops + 1, slot, missing))
        return false;
    }
    else
    {
      if (*slot >= MUTABLE_MEMBER_LIMIT)
        return false;
      if (mutable_member_is_required (st, insn, *plm_ops))
        mutable_member_mask_set (missing, *slot);
      (*slot)++;
    }
    ops_csr += 2;
  }
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum normalize_pl_member_result dds_stream_normalize_pl_member (struct normalize_state const * const st, uint32_t * restrict const off, const uint32_t m_id, const uint32_t *ops, uint32_t *slot, uint32_t missing[MUTABLE_MEMBER_MASK_WORDS], uint32_t seen[MUTABLE_MEMBER_MASK_WORDS])
{
  uint32_t insn, ops_csr = 0;
  enum normalize_pl_member_result result = NPMR_NOT_FOUND;
  while (result == NPMR_NOT_FOUND && (insn = ops[ops_csr]) != DDS_OP_RTS)
  {
    assert (DDS_OP (insn) == DDS_OP_PLM);
    uint32_t flags = DDS_PLM_FLAGS (insn);
    const uint32_t *plm_ops = ops + ops_csr + DDS_OP_ADR_PLM (insn);
    if (flags & DDS_OP_FLAG_BASE)
    {
      assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
      plm_ops++; /* skip PLC to go to first PLM from base type */
      result = dds_stream_normalize_pl_member (st, off, m_id, plm_ops, slot, missing, seen);
    }
    else if (ops[ops_csr + 1] == m_id)
    {
      if (*slot >= MUTABLE_MEMBER_LIMIT || mutable_member_mask_test (seen, *slot))
        return NPMR_ERROR;
      const uint32_t matched_slot = *slot;
      mutable_member_mask_set (seen, matched_slot);
      enum dds_stream_normalize_result nres = stream_normalize_data_impl (st, off, &plm_ops, CDR_PL_MEMBER);
      switch (nres)
      {
        case DDS_STREAM_NORMALIZE_SUCCESS:
          mutable_member_mask_clear (missing, matched_slot);
          result = NPMR_FOUND;
          break;
        case DDS_STREAM_NORMALIZE_DISCARD:
          mutable_member_mask_clear (missing, matched_slot);
          result = NPMR_DISCARD;
          break;
        case DDS_STREAM_NORMALIZE_ERROR: result = NPMR_ERROR; break;
      }
      break;
    }
    else
    {
      if (*slot >= MUTABLE_MEMBER_LIMIT)
        return NPMR_ERROR;
      (*slot)++;
    }
    ops_csr += 2;
  }
  return result;
}


ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_xcdr1_pl (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  uint32_t missing[MUTABLE_MEMBER_MASK_WORDS] = { 0 };
  uint32_t seen[MUTABLE_MEMBER_MASK_WORDS] = { 0 };
  uint32_t required_slot = 0;
  if (!dds_stream_pl_required_mask (st, *ops, &required_slot, missing))
    return normalize_error ();

  bool paramlist_end = false;
  do
  {
    uint32_t phdr_mid;
    uint32_t param_length = 0;
    bool must_understand = false;
    switch (stream_read_normalize_xcdr1_paramheader (st, off, &param_length, &must_understand, &phdr_mid))
    {
      case NPHR1_ERROR:
        return normalize_error ();
      case NPHR1_LIST_END:
        paramlist_end = true;
        break;
      case NPHR1_NOT_FOUND:
        if (must_understand) // must_understand and unknown means we have to reject the input
          return normalize_error ();
        *off += param_length;
        break;
      case NPHR1_NOT_PRESENT:
      case NPHR1_PRESENT: {
        // In a mutable parameter list, a zero-length parameter is still a present
        // member.  Optional absence is encoded by omitting the member entirely.
        // see remark on XCDR1 parameter alignment rules above
        const uint32_t input_offset = *off;

        // reject if fewer than msz bytes remain in declared size of the parameter list
        if (param_length > st->size - *off)
          return normalize_error ();
        // don't allow member values that exceed its declared size
        const struct normalize_state st1 = offset_and_shorten_normalize_state (st, input_offset, param_length);
        uint32_t off1 = 0;
        uint32_t slot = 0;
        switch (dds_stream_normalize_pl_member (&st1, &off1, phdr_mid, *ops, &slot, missing, seen))
        {
          case NPMR_NOT_FOUND: // FIXME: can now fix this FIXME!
            /* FIXME: the caller should be able to differentiate between a sample that
              is dropped because of an unknown member that has the must-understand flag
              and a sample that is dropped because the data is invalid. This requires
              changes in the cdrstream interface, but also in the serdata interface to
              pass the return value to ddsi_receive. */
            if (must_understand)
              return normalize_error ();
            break;
          case NPMR_FOUND:
            // For final types, off1 == param_length must hold according to XTypes 1.3.
            // Unfortunately RTI only implements this starting from Connext 7.3.0 and
            // then only if some special options are set, so we can't check.
            //
            // XTypes 1.1 and RTI default behaviour is to pad the value length to the
            // next multiple of 4.  This causes an ambiguity when deserializing an
            // appendable type.
            //
            // For appendable types, we don't expect to consume all param_length bytes.
            //
            // The only practical compromise is to accept padding under all
            // circumstances ...
            break;
          case NPMR_DISCARD:
            return normalize_discard ();
          case NPMR_ERROR:
            return normalize_error ();
        }
        *off += param_length;
        break;
      }
    }
  }
  while (!paramlist_end);

  if (mutable_member_mask_nonzero (missing))
    return normalize_error ();

  /* skip all PLM-memberid pairs */
  while (**ops != DDS_OP_RTS)
    *ops += 2;

  return normalize_success ();
}


ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_xcdr2_pl (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops)
{
  uint32_t missing[MUTABLE_MEMBER_MASK_WORDS] = { 0 };
  uint32_t seen[MUTABLE_MEMBER_MASK_WORDS] = { 0 };
  uint32_t required_slot = 0;
  if (!dds_stream_pl_required_mask (st, *ops, &required_slot, missing))
    return normalize_error ();

  /* normalize DHEADER */
  uint32_t pl_sz;
  if (!read_and_normalize_uint32 (st, off, &pl_sz))
    return normalize_error ();
  // reject if fewer than pl_sz bytes remain in the input
  if (pl_sz > st->size - *off)
    return normalize_error ();
  const struct normalize_state st1 = shorten_normalize_state (st, *off + pl_sz);
  bool discard = false;
  while (*off < st1.size && !discard)
  {
    /* normalize EMHEADER */
    uint32_t em_hdr;
    if (!read_and_normalize_uint32 (&st1, off, &em_hdr))
      return normalize_error ();
    uint32_t lc = EMHEADER_LENGTH_CODE (em_hdr), m_id = EMHEADER_MEMBERID (em_hdr), msz;
    bool must_understand = em_hdr & EMHEADER_FLAG_MUSTUNDERSTAND;
    switch (lc)
    {
      case LENGTH_CODE_1B: case LENGTH_CODE_2B: case LENGTH_CODE_4B: case LENGTH_CODE_8B:
        msz = 1u << lc;
        break;
      case LENGTH_CODE_NEXTINT:
        /* NEXTINT */
        if (!read_and_normalize_uint32 (&st1, off, &msz))
          return normalize_error ();
        break;
      case LENGTH_CODE_ALSO_NEXTINT: case LENGTH_CODE_ALSO_NEXTINT4: case LENGTH_CODE_ALSO_NEXTINT8:
        /* length is part of serialized data */
        if (!peek_and_normalize_uint32 (&st1, off, &msz))
          return normalize_error ();
        if (lc > LENGTH_CODE_ALSO_NEXTINT)
        {
          uint32_t shift = lc - 4;
          if (msz > UINT32_MAX >> shift)
            return normalize_error ();
          msz <<= shift;
        }
        /* length embedded in member does not include it's own 4 bytes, we need to be able
           to add those 4; technically perhaps this would be valid CDR but if so, we don't
           support it */
        if (msz > UINT32_MAX - 4)
          return normalize_error ();
        else
          msz += 4;
        break;
      default:
        abort ();
        break;
    }
    // reject if fewer than msz bytes remain in declared size of the parameter list
    if (msz > st1.size - *off)
      return normalize_error ();
    // don't allow member values that exceed its declared size
    const struct normalize_state st2 = shorten_normalize_state (&st1, *off + msz);
    uint32_t slot = 0;
    switch (dds_stream_normalize_pl_member (&st2, off, m_id, *ops, &slot, missing, seen))
    {
      case NPMR_NOT_FOUND:
        /* FIXME: the caller should be able to differentiate between a sample that
           is dropped because of an unknown member that has the must-understand flag
           and a sample that is dropped because the data is invalid. This requires
           changes in the cdrstream interface, but also in the serdata interface to
           pass the return value to ddsi_receive. */
        if (must_understand)
          return normalize_error ();
        *off = st2.size;
        break;
      case NPMR_DISCARD:
        discard = true;
        /* fall through */
      case NPMR_FOUND:
        /* XCDR2 final can't be changed, appendable is delimited, mutable always runs
           to the end and so no padding at the end of a parameter is ever needed.

           read & print make this assumption but verify it. */
        if (*off != st2.size)
          return normalize_error ();
        break;
      case NPMR_ERROR: // FIXME: add DISCARD case
        return normalize_error ();
    }
  }

  if (mutable_member_mask_nonzero (missing))
    return normalize_error ();

  /* skip all PLM-memberid pairs */
  while (**ops != DDS_OP_RTS)
    *ops += 2;

  return discard ? normalize_discard () : normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_plc (struct normalize_state const * const st, uint32_t * restrict const off, uint32_t const * * const ops, enum cdr_member_scope scope)
{
  if (op_is_union_adr (**ops))
  {
    if (st->cdr_kind != CDR_KIND_DATA && !member_is_selected_key (**ops, scope))
    {
      *ops = dds_stream_skip_adr_insns (**ops, *ops);
      return normalize_success ();
    }
    return normalize_uni (st, off, ops, true);
  }
  else if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return stream_normalize_xcdr2_pl (st, off, ops);
  else
    return stream_normalize_xcdr1_pl (st, off, ops);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_data_impl (struct normalize_state const * restrict const st, uint32_t * restrict const off, uint32_t const * * const ops, const enum cdr_member_scope scope)
{
  enum dds_stream_normalize_result res;
  if (st->cdr_kind == CDR_KIND_KEYHASH)
  {
    *ops = keyhash_union_body (*ops);
    const struct dds_cdrstream_keyholder_layout *layout = keyholder_layout (st->mid_table, *ops);
    if (layout != NULL)
    {
      for (uint32_t i = 0; i < layout->n; i++)
      {
        const uint32_t *member = layout->members[i].op;
        if ((res = stream_normalize_adr (st, off, &member, CDR_FIELDS)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
      }
      *ops = layout->end;
      return normalize_success ();
    }
  }
  uint32_t insn;
  while ((insn = **ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        if ((res = stream_normalize_adr (st, off, ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        break;
      }
      case DDS_SOP_JSR: {
        if (DDS_OP_JUMP (insn) > 0)
        {
          uint32_t const * jsr_ops = *ops + DDS_OP_JUMP (insn);
          if ((res = stream_normalize_data_impl (st, off, &jsr_ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
        } else {
          if (st->depth >= NORMALIZE_MAX_DEPTH)
            return normalize_recursion_error (st);
          struct normalize_state st1 = nested_normalize_state (st);
          uint32_t const * jsr_ops = *ops + DDS_OP_JUMP (insn);
          if ((res = stream_normalize_data_impl (&st1, off, &jsr_ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
        }
        (*ops)++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID: {
        abort ();
        break;
      }
      case DDS_SOP_DLC: {
        if (st->xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
        {
          if ((res = stream_normalize_delimited (st, off, ops, delimited_scope (scope))) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
        }
        else
        {
          uint32_t dsize = st->size;
          if ((res = stream_normalize_delimited_impl (st, off, ops, dsize, delimited_scope (scope))) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
        }
        break;
      }
      case DDS_SOP_PLC: {
        (*ops)++;
        if ((res = stream_normalize_plc (st, off, ops, scope)) != DDS_STREAM_NORMALIZE_SUCCESS)
          return res;
        break;
      }
    }
  }
  return normalize_success ();
}

enum dds_stream_normalize_result dds_stream_normalize_xcdr2_data (char * restrict data, uint32_t * restrict off, uint32_t size, bool bswap, const uint32_t *ops)
{
  assert (dds_stream_mutable_member_counts_within_limit (ops));
  const struct dds_cdrstream_desc_mid_table empty_mid_table = { .table = (struct ddsrt_hh *) &ddsrt_hh_empty, .op0 = ops };
  const uint32_t *tmp_ops = ops;
  const struct normalize_state st = {
    .data = (unsigned char * restrict) data,
    .size = size,
    .bswap = bswap,
    .dheader = false,
    .max_align_lg2 = 2,
    .xcdr_version = DDSI_RTPS_CDR_ENC_VERSION_2,
    .cdr_kind = CDR_KIND_DATA,
    .mid_table = &empty_mid_table
#ifndef NDEBUG
    , .stack_witness = &st
#endif
  };
  return stream_normalize_data_impl (&st, off, &tmp_ops, CDR_FIELDS);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2, 3))
static enum dds_stream_normalize_result stream_normalize_key_impl (struct normalize_state const * restrict const st, uint32_t *offs, const uint32_t *ops, uint16_t key_offset_count, const uint32_t * key_offset_insn)
{
  enum dds_stream_normalize_result res;
  uint32_t insn = ops[0];
  assert (key_optimized_allowed (insn));
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: if (!normalize_bool (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_1BY: if (!normalize_uint8 (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_2BY: if (!normalize_uint16 (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_4BY: if (!normalize_uint32 (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_ENU: if ((res = normalize_enum (st, offs, ops, ops[2], false)) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_BMK: if ((res = normalize_bitmask (st, offs, ops, bitmask_bits_hl (ops[2], ops[3]), false)) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_8BY: if (!normalize_uint64 (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_16BY: if (!normalize_uint128 (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_STR: if ((res = normalize_string (st, offs, SIZE_MAX, TC_REJECT)) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_WSTR: if ((res = normalize_wstring (st, offs, SIZE_MAX, TC_REJECT)) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_BST: if ((res = normalize_string (st, offs, ops[2], tryconstruct_mode (insn, false))) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_BWSTR: if ((res = normalize_wstring (st, offs, ops[2], tryconstruct_mode (insn, false))) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_WCHAR: if (!normalize_wchar (st, offs)) return normalize_error (); break;
    case DDS_SOP_VAL_ARR: if ((res = normalize_arr (st, offs, &ops)) != DDS_STREAM_NORMALIZE_SUCCESS) return res; break;
    case DDS_SOP_VAL_EXT: {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      if ((res = stream_normalize_key_impl (st, offs, jsr_ops, --key_offset_count, ++key_offset_insn)) != DDS_STREAM_NORMALIZE_SUCCESS)
        return res;
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU:
      abort ();
      break;
  }
  return normalize_success ();
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static enum dds_stream_normalize_result stream_normalize_key (struct normalize_state const * restrict const st, const struct dds_cdrstream_desc *desc, uint32_t * const actual_size)
{
  enum dds_stream_normalize_result res;
  uint32_t offs = 0;

  if (desc->flagset & DDS_TOPIC_KEY_USE_REGULAR)
  {
    /* For key fields that need key-mode traversal, use the regular normalize
       functions. */
    const uint32_t *tmp_ops = desc->ops.ops;
    // FIXME: st->mid_table = &desc->member_ids;
    if ((res = stream_normalize_data_impl (st, &offs, &tmp_ops, CDR_FIELDS)) != DDS_STREAM_NORMALIZE_SUCCESS)
      return res;
  }
  else
  {
    /* For types that only have key fields in aggregated types with final
       extensibility, iterate over the keys (in definition order) and jump
       to key offset in ops */
    for (uint32_t i = 0; i < desc->keys.nkeys; i++)
    {
      const uint32_t *op = desc->ops.ops + desc->keys.keys_definition_order[i].ops_offs;
      switch (DDS_OP (*op))
      {
        case DDS_SOP_KOF: {
          uint16_t n_offs = DDS_OP_LENGTH (*op);
          if ((res = stream_normalize_key_impl (st, &offs, desc->ops.ops + op[1], --n_offs, op + 2)) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
          break;
        }
        case DDS_SOP_ADR: {
          if ((res = stream_normalize_key_impl (st, &offs, op, 0, NULL)) != DDS_STREAM_NORMALIZE_SUCCESS)
            return res;
          break;
        }
        default:
          abort ();
          break;
      }
    }
  }
  *actual_size = offs;
  return normalize_success ();
}

enum dds_stream_normalize_result dds_stream_normalize_with_flags (void *data, uint32_t size, bool bswap, enum dds_cdr_enc_version xcdr_version, const struct dds_cdrstream_desc *desc, bool just_key, uint32_t flags, uint32_t *actual_size)
{
  if (just_key && desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, &dds_cdrstream_default_allocator))
      return DDS_STREAM_NORMALIZE_ERROR;
    const enum dds_stream_normalize_result ret = dds_stream_normalize_with_flags (data, size, bswap, xcdr_version, &tmp, just_key, flags, actual_size);
    fini_standalone_keys (&tmp, &dds_cdrstream_default_allocator);
    return ret;
  }
  if (size > CDR_SIZE_MAX)
    return normalize_error ();

  const struct normalize_state st = {
    .data = (unsigned char * restrict) data,
    .size = size,
    .bswap = bswap,
    .dheader = false,
    .max_align_lg2 = (xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1) ? 3 : 2,
    .xcdr_version = xcdr_version,
    .cdr_kind = just_key ? CDR_KIND_KEY : CDR_KIND_DATA,
    .normalize_flags = flags,
    .mid_table = &desc->member_ids
#ifndef NDEBUG
  , .stack_witness = &st
#endif
  };

  if (!just_key)
  {
    const uint32_t *tmp_ops = desc->ops.ops;
    *actual_size = 0;
    const enum dds_stream_normalize_result res = stream_normalize_data_impl (&st, actual_size, &tmp_ops, CDR_FIELDS);
    /* A sample that ends before the reader's type does is invalid (see the
       required-member checks in the normalizer), but a sample that continues
       beyond it may be the serialized form of a different, assignable type.
       Rejecting that is only correct if the reader knows that is not the case,
       hence the opt-in flag. */
    if (res == DDS_STREAM_NORMALIZE_SUCCESS &&
        (flags & DDS_STREAM_NORMALIZE_FLAG_REQUIRE_FULL_CONSUMPTION) &&
        *actual_size != size)
      return normalize_error ();
    return res;
  }
  else
  {
    // Normalizing a key cannot result in a DISCARD, because key member types must
    // exactly match for types to be assignable
    switch (stream_normalize_key (&st, desc, actual_size))
    {
      case DDS_STREAM_NORMALIZE_SUCCESS:
        return DDS_STREAM_NORMALIZE_SUCCESS;
      case DDS_STREAM_NORMALIZE_DISCARD:
      case DDS_STREAM_NORMALIZE_ERROR:
        break;
    }
    return DDS_STREAM_NORMALIZE_ERROR;
  }
}

enum dds_stream_normalize_result dds_stream_normalize (void *data, uint32_t size, bool bswap, enum dds_cdr_enc_version xcdr_version, const struct dds_cdrstream_desc *desc, bool just_key, uint32_t *actual_size)
{
  return dds_stream_normalize_with_flags (data, size, bswap, xcdr_version, desc, just_key, DDS_STREAM_NORMALIZE_FLAG_NONE, actual_size);
}

enum dds_stream_normalize_result dds_stream_normalize_to_istream_with_flags (dds_istream_t *is, void *data, uint32_t size, bool bswap, enum dds_cdr_enc_version xcdr_version, const struct dds_cdrstream_desc *desc, bool just_key, uint32_t flags, uint32_t *actual_size)
{
  const enum dds_stream_normalize_result res =
    dds_stream_normalize_with_flags (data, size, bswap, xcdr_version, desc, just_key, flags, actual_size);
  if (res == DDS_STREAM_NORMALIZE_SUCCESS)
    dds_istream_init_well_formed (is, *actual_size, data, xcdr_version);
  else
  {
    *actual_size = 0;
    dds_istream_reset_empty (is, xcdr_version);
  }
  return res;
}

enum dds_stream_normalize_result dds_stream_normalize_to_istream (dds_istream_t *is, void *data, uint32_t size, bool bswap, enum dds_cdr_enc_version xcdr_version, const struct dds_cdrstream_desc *desc, bool just_key, uint32_t *actual_size)
{
  return dds_stream_normalize_to_istream_with_flags (is, data, size, bswap, xcdr_version, desc, just_key, DDS_STREAM_NORMALIZE_FLAG_NONE, actual_size);
}

enum dds_stream_normalize_result dds_stream_normalize_xcdr2_data_to_istream (dds_istream_t *is, char *data, uint32_t *off, uint32_t size, bool bswap, const uint32_t *ops)
{
  const uint32_t start = *off;
  const enum dds_stream_normalize_result res =
    dds_stream_normalize_xcdr2_data (data, off, size, bswap, ops);
  if (res == DDS_STREAM_NORMALIZE_SUCCESS)
    dds_istream_init_well_formed (is, *off - start, data + start, DDSI_RTPS_CDR_ENC_VERSION_2);
  else
  {
    *off = start;
    dds_istream_reset_empty (is, DDSI_RTPS_CDR_ENC_VERSION_2);
  }
  return res;
}

/*******************************************************************************************
 **
 **  Freeing samples
 **
 *******************************************************************************************/

static void stream_free_sample (void *data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope);

static const uint32_t *dds_stream_free_sample_seq (char * restrict addr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  dds_sequence_t * const seq = (dds_sequence_t *) addr;
  uint32_t num = (seq->_buffer == NULL) ? 0 : (seq->_maximum > seq->_length) ? seq->_maximum : seq->_length;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU:
      break;
    case DDS_SOP_VAL_BMK:
      break;
    case DDS_SOP_VAL_STR: {
      if (seq->_release)
      {
        char **ptr = (char **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          allocator->free (ptr[i]);
      }
      break;
    }
    case DDS_SOP_VAL_WSTR: {
      if (seq->_release)
      {
        wchar_t **ptr = (wchar_t **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          allocator->free (ptr[i]);
      }
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
      const uint32_t elem_size = ops[2 + bound_op];
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
      if (*jsr_ops == DDS_OP_RTS)
        break;
      char *ptr = (char *) seq->_buffer;
      for (uint32_t i = 0; i < num; i++)
      {
        stream_free_sample (ptr, allocator, jsr_ops, seq->_release ? CDR_KIND_DATA : cdr_kind, key_scope_for_type (subtype));
        ptr += elem_size;
      }
      break;
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }

  if (seq->_release)
  {
    allocator->free (seq->_buffer);
    seq->_maximum = 0;
    seq->_length = 0;
    seq->_buffer = NULL;
  }
  return skip_sequence_insns (ops);
}

static const uint32_t *dds_stream_free_sample_arr (char * restrict addr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  ops += 2;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t num = *ops++;
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: break;
    case DDS_SOP_VAL_ENU: ops++; break;
    case DDS_SOP_VAL_BMK: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: ops += 2; break;
    case DDS_SOP_VAL_STR: {
      char **ptr = (char **) addr;
      while (num--)
      {
        allocator->free (*ptr);
        *ptr++ = NULL;
      }
      break;
    }
    case DDS_SOP_VAL_WSTR: {
      wchar_t **ptr = (wchar_t **) addr;
      while (num--)
      {
        allocator->free (*ptr);
        *ptr++ = NULL;
      }
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (*ops) - 3;
      const uint32_t jmp = DDS_OP_ADR_JMP (*ops);
      const uint32_t elem_size = ops[1];
      while (num--)
      {
        stream_free_sample (addr, allocator, jsr_ops, cdr_kind, key_scope_for_type (subtype));
        addr += elem_size;
      }
      ops += jmp ? (jmp - 3) : 2;
      break;
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return ops;
}

static const uint32_t *dds_stream_free_sample_uni (char * restrict discaddr, char * restrict baseaddr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  if (!union_has_serialized_case (insn, cdr_kind))
    return ops + DDS_OP_ADR_JMP (ops[3]);

  const uint64_t disc = load_union_discriminant (discaddr, insn);
  uint32_t const * const jeq_op = find_union_case (ops, disc);
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (jeq_op)
  {
    const enum dds_stream_typecode subtype = DDS_JEQ_TYPE (jeq_op[0]);
    void *valaddr = baseaddr + jeq_op[2];

    /* de-reference addr in case of an external member, except strings */
    if (op_type_external (jeq_op[0]))
    {
      assert (DDS_OP (jeq_op[0]) == DDS_OP_JEQ4);
      valaddr = *((char **) valaddr);
      if (!valaddr)
        goto no_ext_member;
    }

    switch (subtype)
    {
      case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: break;
      case DDS_SOP_VAL_STR:
        allocator->free (*((char **) valaddr));
        *((char **) valaddr) = NULL;
        break;
      case DDS_SOP_VAL_WSTR:
        allocator->free (*((wchar_t **) valaddr));
        *((wchar_t **) valaddr) = NULL;
        break;
      case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_BMK:
        stream_free_sample (valaddr, allocator, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]),
            op_type_external (jeq_op[0]) ? CDR_KIND_DATA : cdr_kind, key_scope_for_type (subtype));
        break;
      case DDS_SOP_VAL_EXT:
        abort (); /* not supported */
        break;
    }

    /* free buffer of the external field */
    if (op_type_external (jeq_op[0]))
    {
      allocator->free (valaddr);
      *(void **) (baseaddr + jeq_op[2]) = NULL;
    }
  }
no_ext_member:
  return ops;
}

static const uint32_t *dds_stream_free_sample_plc (char * restrict addr, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  if (op_is_union_adr (*ops))
  {
    if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (*ops, scope))
      return dds_stream_skip_adr_insns (*ops, ops);
    return dds_stream_free_sample_uni (addr + ops[1], addr, allocator, ops, *ops, cdr_kind);
  }

  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_PLM: {
        const uint32_t *plm_ops = ops + DDS_OP_ADR_PLM (insn);
        uint32_t flags = DDS_PLM_FLAGS (insn);
        if (flags & DDS_OP_FLAG_BASE)
        {
          assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
          (void) dds_stream_free_sample_plc (addr, allocator, plm_ops + 1, cdr_kind, scope);
        }
        else
          stream_free_sample (addr, allocator, plm_ops, cdr_kind, CDR_FIELDS);
        ops += 2;
        break;
      }
      default:
        abort (); /* other ops not supported at this point */
        break;
    }
  }
  return ops;
}

static const uint32_t *stream_free_sample_adr_nonexternal (uint32_t insn, void * restrict addr, void * restrict data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  assert (DDS_OP (insn) == DDS_OP_ADR);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: ops += 2; break;
    case DDS_SOP_VAL_STR: {
      allocator->free (*((char **) addr));
      *(char **) addr = NULL;
      ops += 2;
      break;
    }
    case DDS_SOP_VAL_WSTR: {
      allocator->free (*((wchar_t **) addr));
      *(wchar_t **) addr = NULL;
      ops += 2;
      break;
    }
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU: ops += 3; break;
    case DDS_SOP_VAL_BMK: ops += 4; break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: ops = dds_stream_free_sample_seq (addr, allocator, ops, insn, cdr_kind); break;
    case DDS_SOP_VAL_ARR: ops = dds_stream_free_sample_arr (addr, allocator, ops, insn, cdr_kind); break;
    case DDS_SOP_VAL_UNI: ops = dds_stream_free_sample_uni (addr, data, allocator, ops, insn, cdr_kind); break;
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
      stream_free_sample (addr, allocator, jsr_ops, cdr_kind, key_scope_for_value (cdr_kind, jsr_ops));
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU:
      abort (); /* op type STU only supported as subtype */
      break;
  }

  return ops;
}

static const uint32_t *stream_free_sample_adr (uint32_t insn, void * restrict data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  assert (DDS_OP (insn) == DDS_OP_ADR);
  if (!op_type_external (insn))
  {
    void *addr = (char *) data + ops[1];
    ops = stream_free_sample_adr_nonexternal (insn, addr, data, allocator, ops, cdr_kind);
  }
  else
  {
    void **ext_addr = (void **) ((char *) data + ops[1]);
    void *addr = *ext_addr;
    if (addr == NULL)
    {
      ops = dds_stream_skip_adr_insns (insn, ops);
    }
    else
    {
      /* The external object is being released, including all storage it owns. */
      ops = stream_free_sample_adr_nonexternal (insn, addr, data, allocator, ops, CDR_KIND_DATA);
      allocator->free (*ext_addr);
      *ext_addr = NULL;
    }
  }
  return ops;
}

static void stream_free_sample (void *data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
          ops = dds_stream_skip_adr_insns (insn, ops);
        else
          ops = stream_free_sample_adr (insn, data, allocator, ops, cdr_kind);
        break;
      case DDS_SOP_JSR:
        stream_free_sample (data, allocator, ops + DDS_OP_JUMP (insn), cdr_kind, scope);
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        ops++;
        break;
      case DDS_SOP_PLC:
        ops = dds_stream_free_sample_plc (data, allocator, ops + 1, cdr_kind, scope);
        break;
    }
  }
}

void dds_stream_free_sample (void *data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops)
{
  stream_free_sample (data, allocator, ops, CDR_KIND_DATA, CDR_FIELDS);
}

void dds_stream_free_key (void *data, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops)
{
  stream_free_sample (data, allocator, ops, CDR_KIND_KEY, CDR_FIELDS);
}

/*******************************************************************************************
 **
 **  Extracting key/keyhash (the only difference that a keyhash MUST be big-endian,
 **  padding MUST be cleared, and that it may be necessary to run the value through
 **  MD5.
 **
 *******************************************************************************************/

ddsrt_nonnull ((1, 2, 3, 4, 5))
static void dds_stream_extract_key_from_key_prim_op (dds_istream_t *is, restrict_ostream_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint16_t key_offset_count, const uint32_t * key_offset_insn)
{
  const uint32_t insn = *ops;
  assert ((insn & DDS_OP_FLAG_KEY) && ((DDS_OP (insn)) == DDS_OP_ADR));
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: dds_os_put1 (os, allocator, dds_is_get1 (is)); break;
    case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_2BY: dds_os_put2 (os, allocator, dds_is_get2 (is)); break;
    case DDS_SOP_VAL_4BY: dds_os_put4 (os, allocator, dds_is_get4 (is)); break;
    case DDS_SOP_VAL_8BY: dds_os_put8 (os, allocator, dds_is_get8 (is)); break;
    case DDS_SOP_VAL_16BY: dds_os_put16 (os, allocator, dds_is_get16 (is)); break;
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: dds_os_put1 (os, allocator, dds_is_get1 (is)); break;
        case 2: dds_os_put2 (os, allocator, dds_is_get2 (is)); break;
        case 4: dds_os_put4 (os, allocator, dds_is_get4 (is)); break;
        case 8: assert (DDS_OP_TYPE(insn) == DDS_SOP_VAL_BMK); dds_os_put8 (os, allocator, dds_is_get8 (is)); break;
        default: abort ();
      }
      break;
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: {
      uint32_t sz = dds_is_get4 (is);
      dds_os_put4 (os, allocator, sz);
      dds_os_put_bytes_base (&os->x, allocator, is->m_buffer + is->m_index, sz);
      is->m_index += sz;
      break;
    }
    case DDS_SOP_VAL_BST:  {
      const uint32_t maxsz = ops[2]; // maxsz and CDR both include '\0'
      const uint32_t srcsz = dds_is_get4 (is); // string length remains unpatched
      const uint32_t dstsz = (srcsz <= maxsz) ? srcsz : (tryconstruct_mode (insn, false) == TC_TRIM) ? maxsz : 1;
      dds_os_put4 (os, allocator, dstsz);
      dds_os_put_bytes_base (&os->x, allocator, is->m_buffer + is->m_index, dstsz);
      is->m_index += srcsz;
      break;
    }
    case DDS_SOP_VAL_BWSTR: {
      const uint32_t maxsz = 2 * (ops[2] - 1); // maxsz includes L'\0', CDR excludes it
      const uint32_t srcsz = dds_is_get4 (is); // string length remains unpatched
      const uint32_t dstsz = (srcsz <= maxsz) ? srcsz : (tryconstruct_mode (insn, false) == TC_TRIM) ? maxsz : 0;
      dds_os_put4 (os, allocator, dstsz);
      dds_os_put_bytes_base (&os->x, allocator, is->m_buffer + is->m_index, dstsz);
      is->m_index += srcsz;
      break;
    }
    case DDS_SOP_VAL_ARR: {
      const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
      const uint32_t is_xcdrv = is->m_xcdr_version;
      const uint32_t os_xcdrv = os->x.m_xcdr_version;
      uint32_t elem_size, offs = 0;
      if (is_dheader_needed (subtype, os_xcdrv))
      {
        /* In case of non-primitive element type, reserve space for DHEADER in the
         output stream, and skip the DHEADER in the input */
        dds_os_reserve4 (os, allocator);
        offs = os->x.m_index;
      }
      if (is_dheader_needed (subtype, is_xcdrv))
        (void) dds_is_get4 (is);
      if (is_primitive_type (subtype))
        elem_size = get_primitive_size (subtype);
      else if (subtype == DDS_SOP_VAL_ENU || subtype == DDS_SOP_VAL_BMK)
        elem_size = DDS_OP_TYPE_SZ (insn);
      else
        abort ();
      const align_t is_cdr_align = dds_cdr_get_align (is_xcdrv, elem_size);
      const align_t os_cdr_align = dds_cdr_get_align (os_xcdrv, elem_size);
      const uint32_t num = ops[2];
      dds_cdr_alignto (is, is_cdr_align);
      dds_cdr_alignto_clear_and_resize_base (&os->x, allocator, os_cdr_align, num * elem_size);
      void * const dst = os->x.m_buffer + os->x.m_index;
      dds_is_get_bytes (is, dst, num, elem_size);
      os->x.m_index += num * elem_size;
      /* set DHEADER */
      if (is_dheader_needed (subtype, os_xcdrv))
        *((uint32_t *) (os->x.m_buffer + offs - 4)) = os->x.m_index - offs;
      break;
    }
    case DDS_SOP_VAL_EXT: {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      dds_stream_extract_key_from_key_prim_op (is, os, allocator, mid_table, jsr_ops, --key_offset_count, ++key_offset_insn);
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      abort ();
      break;
    }
  }
}

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN
static void dds_stream_swap_copy (void * restrict vdst, const void *vsrc, uint32_t size, uint32_t num)
{
  assert (size == 1 || size == 2 || size == 4 || size == 8);
  switch (size)
  {
    case 1:
      memcpy (vdst, vsrc, num);
      break;
    case 2: {
      const uint16_t *src = vsrc;
      uint16_t *dst = vdst;
      for (uint32_t i = 0; i < num; i++)
        dst[i] = ddsrt_bswap2u (src[i]);
      break;
    }
    case 4: {
      const uint32_t *src = vsrc;
      uint32_t *dst = vdst;
      for (uint32_t i = 0; i < num; i++)
        dst[i] = ddsrt_bswap4u (src[i]);
      break;
    }
    case 8: {
      const uint32_t *src = vsrc;
      uint32_t *dst = vdst;
      for (uint32_t i = 0; i < 2 * num; i += 2)
      {
        dst[i + 0] = ddsrt_bswap4u (src[i + 1]);
        dst[i + 1] = ddsrt_bswap4u (src[i + 0]);
      }
      break;
    }
    case 16: {
      const uint32_t *src = vsrc;
      uint32_t *dst = vdst;
      for (uint32_t i = 0; i < 4 * num; i += 4)
      {
        dst[i + 0] = ddsrt_bswap4u (src[i + 3]);
        dst[i + 1] = ddsrt_bswap4u (src[i + 2]);
        dst[i + 2] = ddsrt_bswap4u (src[i + 1]);
        dst[i + 3] = ddsrt_bswap4u (src[i + 0]);
      }
      break;
    }
  }
}

ddsrt_nonnull ((1, 2, 3, 4, 5))
static void dds_stream_extract_keyBE_from_key_prim_op (dds_istream_t *is, restrict_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint16_t key_offset_count, const uint32_t * key_offset_insn)
{
  const uint32_t insn = *ops;
  assert ((insn & DDS_OP_FLAG_KEY) && ((DDS_OP (insn)) == DDS_OP_ADR));
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: dds_os_put1BE (os, allocator, dds_is_get1 (is)); break;
    case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_2BY: dds_os_put2BE (os, allocator, dds_is_get2 (is)); break;
    case DDS_SOP_VAL_4BY: dds_os_put4BE (os, allocator, dds_is_get4 (is)); break;
    case DDS_SOP_VAL_8BY: dds_os_put8BE (os, allocator, dds_is_get8 (is)); break;
    case DDS_SOP_VAL_16BY: dds_os_put16BE (os, allocator, dds_is_get16 (is)); break;
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: dds_os_put1BE (os, allocator, dds_is_get1 (is)); break;
        case 2: dds_os_put2BE (os, allocator, dds_is_get2 (is)); break;
        case 4: dds_os_put4BE (os, allocator, dds_is_get4 (is)); break;
        case 8: assert (DDS_OP_TYPE (insn) == DDS_SOP_VAL_BMK); dds_os_put8BE (os, allocator, dds_is_get8 (is)); break;
        default: abort ();
      }
      break;
    case DDS_SOP_VAL_STR: {
      uint32_t sz = dds_is_get4 (is);
      dds_os_put4BE (os, allocator, sz);
      dds_os_put_bytes_base (&os->x, allocator, is->m_buffer + is->m_index, sz);
      is->m_index += sz;
      break;
    }
    case DDS_SOP_VAL_BST:  {
      const uint32_t maxsz = ops[2]; // maxsz and CDR both include '\0'
      const uint32_t srcsz = dds_is_get4 (is); // string length remains unpatched
      const uint32_t dstsz = (srcsz <= maxsz) ? srcsz : (tryconstruct_mode (insn, false) == TC_TRIM) ? maxsz : 1;
      dds_os_put4BE (os, allocator, dstsz);
      dds_os_put_bytes_base (&os->x, allocator, is->m_buffer + is->m_index, dstsz);
      is->m_index += srcsz;
      break;
    }
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: {
      // The bound includes the in-memory terminator. CDR carries a byte count without it.
      const uint32_t maxsz = DDS_OP_TYPE (insn) == DDS_SOP_VAL_BWSTR ? 2 * (ops[2] - 1) : UINT32_MAX;
      const uint32_t srcsz = dds_is_get4 (is); // string length remains unpatched
      const uint32_t dstsz = (srcsz <= maxsz) ? srcsz : (tryconstruct_mode (insn, false) == TC_TRIM) ? maxsz : 0;
      dds_os_put4BE (os, allocator, dstsz);
      dds_cdr_resize (&os->x, allocator, dstsz);
      dds_stream_swap_copy (os->x.m_buffer + os->x.m_index, is->m_buffer + is->m_index, 2, dstsz / 2);
      os->x.m_index += dstsz;
      is->m_index += srcsz;
      break;
    }
    case DDS_SOP_VAL_ARR: {
      const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
      uint32_t elem_size, offs = 0;
      const uint32_t is_xcdrv = is->m_xcdr_version;
      const uint32_t os_xcdrv = os->x.m_xcdr_version;
      if (is_dheader_needed (subtype, os_xcdrv))
      {
        /* In case of non-primitive element type, reserve space for DHEADER in the
         output stream, and skip the DHEADER in the input */
        dds_os_reserve4BE (os, allocator);
        offs = os->x.m_index;
      }
      if (is_dheader_needed (subtype, is_xcdrv))
      {
        (void) dds_is_get4 (is);
      }
      if (is_primitive_type (subtype))
        elem_size = get_primitive_size (subtype);
      else if (subtype == DDS_SOP_VAL_ENU || subtype == DDS_SOP_VAL_BMK)
        elem_size = DDS_OP_TYPE_SZ (insn);
      else
        abort ();
      const align_t is_cdr_align = dds_cdr_get_align (is_xcdrv, elem_size);
      const align_t os_cdr_align = dds_cdr_get_align (os_xcdrv, elem_size);
      const uint32_t num = ops[2];
      dds_cdr_alignto (is, is_cdr_align);
      dds_cdr_alignto_clear_and_resize_base (&os->x, allocator, os_cdr_align, num * elem_size);
      void const * const src = is->m_buffer + is->m_index;
      void * const dst = os->x.m_buffer + os->x.m_index;
      dds_stream_swap_copy (dst, src, elem_size, num);
      os->x.m_index += num * elem_size;
      is->m_index += num * elem_size;

      /* set DHEADER */
      if (is_dheader_needed (subtype, os_xcdrv))
        *((uint32_t *) (os->x.m_buffer + offs - 4)) = ddsrt_toBE4u(os->x.m_index - offs);
      break;
    }
    case DDS_SOP_VAL_EXT: {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      dds_stream_extract_keyBE_from_key_prim_op (is, os, allocator, mid_table, jsr_ops, --key_offset_count, ++key_offset_insn);
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      abort ();
      break;
    }
  }
}
#endif

ddsrt_nonnull ((1))
static void dds_stream_skip_subtype (dds_istream_t *is, uint32_t num, uint32_t insn, enum dds_stream_typecode subtype, const uint32_t *subops, enum cdr_data_kind cdr_kind)
{
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: {
      const uint32_t elem_size = get_primitive_size (subtype);
      dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, elem_size));
      is->m_index += num * elem_size;
      break;
    }
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      dds_cdr_alignto (is, dds_cdr_get_align (is->m_xcdr_version, elem_size));
      is->m_index += num * elem_size;
      break;
    }
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: {
      for (uint32_t i = 0; i < num; i++)
      {
        const uint32_t len = dds_is_get4 (is);
        is->m_index += len;
      }
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      if (*subops == DDS_OP_RTS)
        break;
      for (uint32_t i = 0; i < num; i++)
        dds_stream_skip_data (is, subops, cdr_kind, key_scope_for_type (subtype));
      break;
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_array (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  const uint32_t insn = *ops;
  assert (DDS_OP_TYPE (insn) == DDS_SOP_VAL_ARR);
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  const uint32_t num = ops[2];

  // if DHEADER present, use its value to skip array
  if (is_dheader_needed (subtype, is->m_xcdr_version))
  {
    const uint32_t sz = dds_is_get4 (is);
    is->m_index += sz;
  }
  else if (type_has_subtype_or_members (subtype))
    dds_stream_skip_subtype (is, num, insn, subtype, ops + DDS_OP_ADR_JSR (ops[3]), cdr_kind);
  else
    dds_stream_skip_subtype (is, num, insn, subtype, NULL, cdr_kind);
  return skip_array_insns (ops);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_sequence (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  const uint32_t insn = *ops;
  uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);

  // if DHEADER present, use its value to skip sequence
  if (is_dheader_needed (subtype, is->m_xcdr_version))
  {
    const uint32_t sz = dds_is_get4 (is);
    is->m_index += sz;
  }
  else
  {
    const uint32_t num = dds_is_get4 (is);
    if (num > 0)
    {
      if (type_has_subtype_or_members (subtype))
        dds_stream_skip_subtype (is, num, insn, subtype, ops + DDS_OP_ADR_JSR (ops[3 + bound_op]), cdr_kind);
      else
        dds_stream_skip_subtype (is, num, insn, subtype, NULL, cdr_kind);
    }
  }
  return skip_sequence_insns (ops);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_union (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  const uint32_t insn = *ops;
  assert (DDS_OP_TYPE (insn) == DDS_SOP_VAL_UNI);
  const uint64_t disc = read_union_discriminant (is, insn);
  if (union_has_serialized_case (insn, cdr_kind))
  {
    const uint32_t *jeq_op = find_union_case (ops, disc);
    if (jeq_op)
    {
      const enum dds_stream_typecode type = DDS_JEQ_TYPE (jeq_op[0]);
      // Bitmask arms also carry their wire size in a separate instruction.
      if (type_has_subtype_or_members (type) || type == DDS_SOP_VAL_BMK)
        dds_stream_skip_data (is, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), cdr_kind, key_scope_for_type (type));
      else
        dds_stream_skip_subtype (is, 1, jeq_op[0], type, NULL, cdr_kind);
    }
  }
  return ops + DDS_OP_ADR_JMP (ops[3]);
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static const uint32_t *dds_stream_skip_member (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  const uint32_t insn = *ops;
  if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);
  if (op_type_optional (insn))
  {
    uint32_t param_len;
    if (!stream_is_member_present (is, &param_len) || is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
    {
      is->m_index += param_len;
      return dds_stream_skip_adr_insns (insn, ops);
    }
  }

  const enum dds_stream_typecode type = DDS_OP_TYPE (insn);
  switch (type)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      dds_stream_skip_subtype (is, 1, insn, type, NULL, cdr_kind);
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
      return dds_stream_skip_sequence (is, ops, cdr_kind);
    case DDS_SOP_VAL_ARR:
      return dds_stream_skip_array (is, ops, cdr_kind);
    case DDS_SOP_VAL_UNI:
      return dds_stream_skip_union (is, ops, cdr_kind);
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;
      dds_stream_skip_data (is, jsr_ops, cdr_kind, key_scope_for_value (cdr_kind, jsr_ops));
      break;
    }
    case DDS_SOP_VAL_STU:
      abort (); /* op type STU only supported as subtype */
  }
  return dds_stream_skip_adr_insns (insn, ops);
}

static void dds_stream_skip_data (dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  if (cdr_kind == CDR_KIND_KEYHASH)
    ops = keyhash_union_body (ops);
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_skip_member (is, ops, cdr_kind, scope);
        break;
      case DDS_SOP_JSR:
        dds_stream_skip_data (is, ops + DDS_OP_JUMP (insn), cdr_kind, scope);
        ops++;
        break;
      case DDS_SOP_DLC: case DDS_SOP_PLC:
        if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
        {
          const uint32_t size = dds_is_get4 (is);
          is->m_index += size;
        }
        else if (DDS_OP (insn) == DDS_SOP_PLC)
        {
          uint32_t param_len;
          while (stream_read_xcdr1_paramheader (is, NULL, &param_len))
            is->m_index += param_len;
        }
        else
        {
          // An XCDR1 appendable value occupies the rest of its enclosing stream.
          is->m_index = is->m_size;
        }
        return;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
    }
  }
}

/*******************************************************************************************
 **
 **  Read/write of samples and keys -- i.e., DDSI payloads.
 **
 *******************************************************************************************/

void dds_stream_read_sample (dds_istream_t *is, void *data, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc *desc)
{
  size_t opt_size = is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 ? desc->opt_size_xcdr1 : desc->opt_size_xcdr2;
  if (opt_size)
  {
    /* Layout of struct & CDR is the same, but sizeof(struct) may include padding at
       the end that is not present in CDR, so we must use type->opt_size_xcdrx to avoid a
       potential out-of-bounds read */
    dds_is_get_bytes (is, data, (uint32_t) opt_size, 1);
  }
  else
  {
    (void) dds_stream_read_impl (is, data, allocator, &desc->member_ids, desc->ops.ops, CDR_FIELDS, CDR_KIND_DATA, SAMPLE_DATA_INITIALIZED);
  }
}

static void dds_stream_read_key_impl (dds_istream_t *is, char *sample, const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, uint16_t key_offset_count, const uint32_t * key_offset_insn, enum sample_data_state sample_state)
{
  void *dst = sample + ops[1];
  uint32_t insn = ops[0];
  assert (key_optimized_allowed (insn));

  if (op_type_external (insn))
    dds_stream_alloc_external (ops, insn, &dst, allocator, CDR_KIND_KEY, &sample_state);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
    case DDS_SOP_VAL_1BY: *((uint8_t *) dst) = dds_is_get1 (is); break;
    case DDS_SOP_VAL_2BY: *((uint16_t *) dst) = dds_is_get2 (is); break;
    case DDS_SOP_VAL_4BY: *((uint32_t *) dst) = dds_is_get4 (is); break;
    case DDS_SOP_VAL_8BY: *((uint64_t *) dst) = dds_is_get8 (is); break;
    case DDS_SOP_VAL_16BY: *((ddsrt_uint128_t *) dst) = dds_is_get16 (is); break;
    case DDS_SOP_VAL_WCHAR: *((wchar_t *) dst) = (wchar_t) dds_is_get2 (is); break;
    case DDS_SOP_VAL_ENU:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *((uint32_t *) dst) = dds_stream_enum_value_from_image (&insn, dds_is_get1 (is)); break;
        case 2: *((uint32_t *) dst) = dds_stream_enum_value_from_image (&insn, dds_is_get2 (is)); break;
        case 4: *((uint32_t *) dst) = dds_is_get4 (is); break;
        default: assert (0);
      }
      break;
    case DDS_SOP_VAL_BMK:
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *((uint8_t *) dst) = dds_is_get1 (is); break;
        case 2: *((uint16_t *) dst) = dds_is_get2 (is); break;
        case 4: *((uint32_t *) dst) = dds_is_get4 (is); break;
        case 8: *((uint64_t *) dst) = dds_is_get8 (is); break;
        default: assert (0);
      }
      break;
    case DDS_SOP_VAL_STR: *((char **) dst) = dds_stream_reuse_string (is, *((char **) dst), allocator, sample_state); break;
    case DDS_SOP_VAL_WSTR: *((wchar_t **) dst) = dds_stream_reuse_wstring (is, *((wchar_t **) dst), allocator, sample_state); break;
    case DDS_SOP_VAL_BST: (void) dds_stream_reuse_string_bound (is, dst, ops[2]); break;
    case DDS_SOP_VAL_BWSTR: (void) dds_stream_reuse_wstring_bound (is, dst, ops[2]); break;
    case DDS_SOP_VAL_ARR: {
      const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
      uint32_t num = ops[2];
      /* In case of non-primitive element type skip the DHEADER in the input */
      if (is_dheader_needed (subtype, is->m_xcdr_version))
        (void) dds_is_get4 (is);
      switch (subtype)
      {
        case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY:
          dds_is_get_bytes (is, dst, num, get_primitive_size (subtype));
          break;
        case DDS_SOP_VAL_ENU:
          switch (DDS_OP_TYPE_SZ (insn))
          {
            case 1:
              for (uint32_t i = 0; i < num; i++)
                ((uint32_t *) dst)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get1 (is));
              break;
            case 2:
              for (uint32_t i = 0; i < num; i++)
                ((uint32_t *) dst)[i] = dds_stream_enum_value_from_image (&insn, dds_is_get2 (is));
              break;
            case 4:
              dds_is_get_bytes (is, dst, num, 4);
              break;
          }
          break;
        case DDS_SOP_VAL_BMK: {
          const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
          dds_is_get_bytes (is, dst, num, elem_size);
          break;
        }
        default:
          abort ();
      }
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: abort (); break;
    case DDS_SOP_VAL_EXT:
    {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      dds_stream_read_key_impl (is, dst, allocator, jsr_ops, --key_offset_count, ++key_offset_insn, sample_state);
      break;
    }
  }
}

bool dds_stream_read_key (dds_istream_t *is, char *sample, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc *desc)
{
  if (desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, allocator))
      return false;
    const bool ret = dds_stream_read_key (is, sample, allocator, &tmp);
    fini_standalone_keys (&tmp, allocator);
    return ret;
  }
  if ((desc->flagset & DDS_TOPIC_KEY_USE_REGULAR) || desc->member_ids.has_empty_key_external)
  {
    /* For key fields that need key-mode traversal, use the regular read
       functions. */
    (void) dds_stream_read_impl (is, sample, allocator, &desc->member_ids, desc->ops.ops, CDR_FIELDS, CDR_KIND_KEY, SAMPLE_DATA_INITIALIZED);
  }
  else
  {
    /* For types that only have key fields in aggregated types with final
       extensibility, iterate over the keys (in definition order) and jump
       to key offset in ops */
    for (uint32_t i = 0; i < desc->keys.nkeys; i++)
    {
      const uint32_t *op = desc->ops.ops + desc->keys.keys_definition_order[i].ops_offs;
      switch (DDS_OP (*op))
      {
        case DDS_SOP_KOF: {
          uint16_t n_offs = DDS_OP_LENGTH (*op);
          dds_stream_read_key_impl (is, sample, allocator, desc->ops.ops + op[1], --n_offs, op + 2, SAMPLE_DATA_INITIALIZED);
          break;
        }
        case DDS_SOP_ADR: {
          dds_stream_read_key_impl (is, sample, allocator, op, 0, NULL, SAMPLE_DATA_INITIALIZED);
          break;
        }
        default:
          abort ();
          break;
      }
    }
  }
  return true;
}

/* A KOF names a leaf. Required external structs without a leaf still need
   native storage, including when several such structs are nested. Keys inside
   collection elements and union arms are already handled by their value reader. */
static void materialize_key_externals (const uint32_t *ops, char *sample, const struct dds_cdrstream_allocator *allocator)
{
  while (*ops != DDS_OP_RTS)
  {
    switch (DDS_OP (*ops))
    {
      case DDS_SOP_DLC: case DDS_SOP_PLC:
        ops++;
        break;
      case DDS_SOP_PLM:
        materialize_key_externals (ops + DDS_OP_ADR_PLM (*ops), sample, allocator);
        ops += 2;
        break;
      case DDS_SOP_JSR:
        materialize_key_externals (ops + DDS_OP_JUMP (*ops), sample, allocator);
        ops++;
        break;
      case DDS_SOP_ADR:
        if ((*ops & DDS_OP_FLAG_KEY) && DDS_OP_TYPE (*ops) == DDS_SOP_VAL_EXT)
        {
          void *addr = sample + ops[1];
          if (op_type_external (*ops))
          {
            enum sample_data_state state = SAMPLE_DATA_INITIALIZED;
            dds_stream_alloc_external (ops, *ops, &addr, allocator, CDR_KIND_KEY, &state);
          }
          materialize_key_externals (ops + DDS_OP_ADR_JSR (ops[2]), addr, allocator);
        }
        ops = dds_stream_skip_adr_insns (*ops, ops);
        break;
      default:
        abort ();
    }
  }
}

/* Follow a key-offset path to the containing C aggregate. Several key fields
   can share an external aggregate, whose other members must remain zeroed. */
static const uint32_t *keyhash_member (const struct dds_cdrstream_desc *desc, uint32_t i, char **base, const struct dds_cdrstream_allocator *allocator)
{
  const uint32_t *op = desc->ops.ops + desc->keys.keys[i].ops_offs;
  if (DDS_OP (*op) == DDS_SOP_KOF)
  {
    const uint16_t n = DDS_OP_LENGTH (*op);
    const uint32_t *offsets = op + 1;
    assert (n > 0);
    op = desc->ops.ops + offsets[0];
    for (uint16_t j = 1; j < n; j++)
    {
      assert (DDS_OP (*op) == DDS_SOP_ADR && DDS_OP_TYPE (*op) == DDS_SOP_VAL_EXT);
      *base += op[1];
      if (op_type_external (*op))
      {
        /* The slot starts null. Reuse the aggregate if an earlier key field allocated it. */
        enum sample_data_state state = SAMPLE_DATA_INITIALIZED;
        void *addr = *base;
        dds_stream_alloc_external (op, *op, &addr, allocator, CDR_KIND_KEY, &state);
        *base = addr;
      }
      op = op + DDS_OP_ADR_JSR (op[2]) + offsets[j];
    }
  }
  assert (DDS_OP (*op) == DDS_SOP_ADR && DDS_OP_TYPE (*op) != DDS_SOP_VAL_EXT);
  return op;
}

bool dds_stream_read_keyhash (const unsigned char keyhash[DDS_FIXED_KEY_MAX_SIZE], void *sample, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc *desc, uint32_t flags)
{
  if (desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, allocator))
      return false;
    const bool ret = dds_stream_read_keyhash (keyhash, sample, allocator, &tmp, flags);
    fini_standalone_keys (&tmp, allocator);
    return ret;
  }
  if (!(desc->flagset & DDS_TOPIC_FIXED_KEY_XCDR2_KEYHASH) || desc->member_ids.keyhash_order_unknown)
    return false;

  union { unsigned char data[DDS_FIXED_KEY_MAX_SIZE]; uint32_t align; } buf;
  memcpy (buf.data, keyhash, sizeof (buf.data));
  uint32_t empty_sequence_budget = KEYHASH_EMPTY_SEQUENCE_BYTES;
  const enum cdr_data_kind cdr_kind = desc->member_ids.keyhash_needs_projection ? CDR_KIND_KEYHASH : CDR_KIND_KEY;
  const struct normalize_state st = {
    .data = buf.data,
    .size = sizeof (buf.data),
    .bswap = DDSRT_ENDIAN != DDSRT_BIG_ENDIAN,
    .max_align_lg2 = 2,
    .xcdr_version = DDSI_RTPS_CDR_ENC_VERSION_2,
    .cdr_kind = cdr_kind,
    .normalize_flags = flags,
    .empty_sequence_budget = &empty_sequence_budget,
    .mid_table = &desc->member_ids
#ifndef NDEBUG
    , .stack_witness = &st
#endif
  };
  uint32_t off = 0;
  for (uint32_t i = 0; i < desc->keys.nkeys; i++)
  {
    char *base = sample;
    const uint32_t *op = keyhash_member (desc, i, &base, allocator);
    const uint32_t start = off;
    const uint32_t *next_op = op;
    if (stream_normalize_adr_impl (&st, &off, &next_op) != DDS_STREAM_NORMALIZE_SUCCESS)
      return false;

    dds_istream_t is;
    dds_istream_init_well_formed (&is, off, buf.data, DDSI_RTPS_CDR_ENC_VERSION_2);
    is.m_index = start;
    op = dds_stream_read_adr (*op, &is, base, allocator, &desc->member_ids, op, op_is_union_adr (*op) ? CDR_SELECTED_UNION : CDR_PL_MEMBER, cdr_kind, SAMPLE_DATA_INITIALIZED);
    if (op != next_op || is.m_index != off)
      return false;
  }

  /* Normalization can coerce a wire value (e.g. a boolean) or skip padding.
     Accept the result only if it identifies precisely the supplied KeyHash. */
  dds_ostreamBE_t os;
  dds_ostreamBE_init (&os, allocator, sizeof (buf.data), DDSI_RTPS_CDR_ENC_VERSION_2);
  if (os.x.m_buffer == NULL)
    return false;
  memset (os.x.m_buffer, 0, sizeof (buf.data));
  const bool valid = dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, allocator, sample, desc)
                     && os.x.m_index == off && memcmp (keyhash, os.x.m_buffer, sizeof (buf.data)) == 0;
  dds_ostreamBE_fini (&os, allocator);
  if (valid && desc->member_ids.has_empty_key_external)
    materialize_key_externals (desc->ops.ops, sample, allocator);
  return valid;
}

/* With no key offsets, the only possible key bytes are the headers of
   appendable or mutable aggregates on the key path. */
static bool key_sample_is_empty (const struct dds_cdrstream_desc *desc)
{
  return desc->keys.nkeys == 0 && !(desc->flagset & DDS_TOPIC_KEY_USE_REGULAR);
}

// Native endianness
#define NAME_BYTE_ORDER_EXT
#include "dds_cdrstream_keys.part.h"
#undef NAME_BYTE_ORDER_EXT

#if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN

// Big-endian implementation
#define NAME_BYTE_ORDER_EXT BE
#include "dds_cdrstream_keys.part.h"
#undef NAME_BYTE_ORDER_EXT

#else /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */

bool dds_stream_write_keyBE (dds_ostreamBE_t *os, enum dds_cdr_key_serialization_kind ser_kind, const struct dds_cdrstream_allocator *allocator, const char *sample, const struct dds_cdrstream_desc *desc)
{
  return dds_stream_write_key (&os->x, ser_kind, allocator, sample, desc);
}

bool dds_stream_extract_keyBE_from_data (dds_istream_t *is, dds_ostreamBE_t *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc *desc)
{
  return dds_stream_extract_key_from_data (is, &os->x, allocator, desc);
}

bool dds_stream_extract_keyBE_from_key (dds_istream_t *is, dds_ostreamBE_t *os, enum dds_cdr_key_serialization_kind ser_kind, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc *desc)
{
  return dds_stream_extract_key_from_key (is, &os->x, ser_kind, allocator, desc);
}

#endif /* if DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN */

/*******************************************************************************************
 **
 **  Pretty-printing
 **
 *******************************************************************************************/

/* Returns true if buffer not yet exhausted, false otherwise */
ddsrt_attribute_warn_unused_result ddsrt_attribute_format_printf(3, 4)
static bool prtf (char **buf, size_t *bufsize, const char *fmt, ...)
{
  va_list ap;
  if (*bufsize == 0)
    return false;
  va_start (ap, fmt);
  int n = vsnprintf (*buf, *bufsize, fmt, ap);
  va_end (ap);
  if (n < 0)
  {
    **buf = 0;
    return false;
  }
  else if ((size_t) n <= *bufsize)
  {
    *buf += (size_t) n;
    *bufsize -= (size_t) n;
    return (*bufsize > 0);
  }
  else
  {
    *buf += *bufsize;
    *bufsize = 0;
    return false;
  }
}

ddsrt_attribute_warn_unused_result
static bool prtf_str (char **buf, size_t *bufsize, dds_istream_t *is)
{
  size_t sz = dds_is_get4 (is);
  bool ret = prtf (buf, bufsize, "\"%s\"", is->m_buffer + is->m_index);
  is->m_index += (uint32_t) sz;
  return ret;
}

ddsrt_attribute_warn_unused_result
static bool prtf_utf32 (char **buf, size_t *bufsize, uint32_t utf32)
{
  unsigned char utf8[5], lead;
  int len;
  if (utf32 <= 0x7f) { lead = 0; len = 1; }
  else if (utf32 <= 0x7ff) { lead = 0xc0; len = 2; }
  else if (utf32 <= 0xffff) { lead = 0xe0; len = 3; }
  else { lead = 0xf0; len = 4; }
  utf8[len] = 0;
  for (int j = len - 1; j > 0; j--) {
    utf8[j] = (unsigned char) ((utf32 & 0x3f) | 0x80);
    utf32 >>= 6;
  }
  utf8[0] = (unsigned char) ((utf32 & 0xff) | lead);
  return prtf (buf, bufsize, "%s", utf8);
}

ddsrt_attribute_warn_unused_result
static bool prtf_wstr (char **buf, size_t *bufsize, dds_istream_t *is)
{
  size_t sz = dds_is_get4 (is);
  bool ret = prtf (buf, bufsize, "\"");
  const uint16_t *src = (const uint16_t *) (is->m_buffer + is->m_index);
  uint16_t w1 = 0;
  uint32_t utf32 = 0;
  for (size_t i = 0; ret && i < sz / 2; i++)
  {
    if (src[i] < 0xd800 || src[i] >= 0xe000)
      utf32 = src[i];
    else if (src[i] >= 0xd800 && src[i] < 0xdc00)
      w1 = src[i];
    else
      utf32 = 0x10000 + (((uint32_t) (w1 - 0xd800) << 10) | (uint32_t) (src[i] - 0xdc00));
    if (utf32)
      ret = prtf_utf32 (buf, bufsize, utf32);
  }
  ret = prtf (buf, bufsize, "\"");
  is->m_index += (uint32_t) sz;
  return ret;
}

static size_t isprint_runlen (const unsigned char *s, size_t n)
{
  size_t m;
  for (m = 0; m < n && s[m] != '"' && isprint (s[m]); m++)
    ;
  return m;
}

ddsrt_attribute_warn_unused_result
static bool prtf_enum_bitmask (char **buf, size_t *bufsize, dds_istream_t *is, uint32_t flags)
{
  switch (DDS_OP_FLAGS_SZ (flags))
  {
    case 1: {
      const uint8_t val = dds_is_get1 (is);
      return prtf (buf, bufsize, "%"PRIu8, val);
    }
    case 2: {
      const uint16_t val = dds_is_get2 (is);
      return prtf (buf, bufsize, "%"PRIu16, val);
    }
    case 4: {
      const uint32_t val = dds_is_get4 (is);
      return prtf (buf, bufsize, "%"PRIu32, val);
    }
    case 8: {
      const uint64_t val = dds_is_get8 (is);
      return prtf (buf, bufsize, "%"PRIu64, val);
    }
    default:
      abort ();
  }
  return false;
}

ddsrt_attribute_warn_unused_result
static bool prtf_simple (char **buf, size_t *bufsize, dds_istream_t *is, enum dds_stream_typecode type, uint32_t flags)
{
  switch (type)
  {
    case DDS_SOP_VAL_BLN: {
      const bool x = dds_is_get1 (is);
      return prtf (buf, bufsize, "%s", x ? "true" : "false");
    }
    case DDS_SOP_VAL_1BY: {
      const union { int8_t s; uint8_t u; } x = { .u = dds_is_get1 (is) };
      if (flags & DDS_OP_FLAG_SGN)
        return prtf (buf, bufsize, "%"PRId8, x.s);
      else
        return prtf (buf, bufsize, "%"PRIu8, x.u);
    }
    case DDS_SOP_VAL_2BY: {
      const union { int16_t s; uint16_t u; } x = { .u = dds_is_get2 (is) };
      if (flags & DDS_OP_FLAG_SGN)
        return prtf (buf, bufsize, "%"PRId16, x.s);
      else
        return prtf (buf, bufsize, "%"PRIu16, x.u);
    }
    case DDS_SOP_VAL_4BY: {
      const union { int32_t s; uint32_t u; float f; } x = { .u = dds_is_get4 (is) };
      if (flags & DDS_OP_FLAG_FP)
        return prtf (buf, bufsize, "%g", x.f);
      else if (flags & DDS_OP_FLAG_SGN)
        return prtf (buf, bufsize, "%"PRId32, x.s);
      else
        return prtf (buf, bufsize, "%"PRIu32, x.u);
    }
    case DDS_SOP_VAL_8BY: {
      const union { int64_t s; uint64_t u; double f; } x = { .u = dds_is_get8 (is) };
      if (flags & DDS_OP_FLAG_FP)
        return prtf (buf, bufsize, "%g", x.f);
      else if (flags & DDS_OP_FLAG_SGN)
        return prtf (buf, bufsize, "%"PRId64, x.s);
      else
        return prtf (buf, bufsize, "%"PRIu64, x.u);
    }
    case DDS_SOP_VAL_16BY: {
      const ddsrt_uint128_t x = dds_is_get16 (is);
      return prtf (buf, bufsize, "%"PRIx64"%08"PRIx64, x.h, x.l);
    }
    case DDS_SOP_VAL_WCHAR: {
      const uint16_t x = dds_is_get2 (is);
      return prtf (buf, bufsize, "L'") && prtf_utf32 (buf, bufsize, x) && prtf (buf, bufsize, "'");
    }
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      return prtf_enum_bitmask (buf, bufsize, is, flags);
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST: return prtf_str (buf, bufsize, is);
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: return prtf_wstr (buf, bufsize, is);
    case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_EXT:
      abort ();
  }
  return false;
}

ddsrt_attribute_warn_unused_result
static bool prtf_simple_array (char **buf, size_t *bufsize, dds_istream_t *is, uint32_t num, enum dds_stream_typecode type, uint32_t flags)
{
  if (!prtf (buf, bufsize, "{"))
    return false;
  switch (type)
  {
    case DDS_SOP_VAL_1BY: {
      size_t i = 0, j;
      while (i < num)
      {
        size_t m = isprint_runlen ((unsigned char *) (is->m_buffer + is->m_index), num - i);
        if (m >= 4)
        {
          if (!prtf (buf, bufsize, "%s\"", i != 0 ? "," : ""))
            return false;
          for (j = 0; j < m; j++)
            if (!prtf (buf, bufsize, "%c", is->m_buffer[is->m_index + j]))
              return false;
          if (!prtf (buf, bufsize, "\""))
            return false;
          is->m_index += (uint32_t) m;
          i += m;
        }
        else
        {
          if (i != 0)
            if (!prtf (buf, bufsize, ","))
              return false;
          if (!prtf_simple (buf, bufsize, is, type, flags))
            return false;
          i++;
        }
      }
      break;
    }
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      for (size_t i = 0; i < num; i++)
      {
        if (i != 0)
          if (!prtf (buf, bufsize, ","))
            return false;
        if (!prtf_enum_bitmask (buf, bufsize, is, flags))
          return false;
      }
      break;
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_16BY:
      for (size_t i = 0; i < num; i++)
      {
        if (i != 0)
          if (!prtf (buf, bufsize, ","))
            return false;
        if (!prtf_simple (buf, bufsize, is, type, flags))
          return false;
      }
      break;
    case DDS_SOP_VAL_SEQ:
    case DDS_SOP_VAL_ARR:
    case DDS_SOP_VAL_UNI:
    case DDS_SOP_VAL_STU:
    case DDS_SOP_VAL_BSQ:
    case DDS_SOP_VAL_EXT:
      abort ();
      break;
  }
  return prtf (buf, bufsize, "}");
}

ddsrt_attribute_warn_unused_result
static const uint32_t *dds_stream_print_sample1 (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, bool add_braces, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind);

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_seq (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  if (is_dheader_needed (subtype, is->m_xcdr_version))
    (void) dds_is_get4 (is);

  const uint32_t num = dds_is_get4 (is);
  if (num == 0)
  {
    if (!prtf (buf, bufsize, "{}"))
      return NULL;
    return skip_sequence_insns (ops);
  }
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      if (!prtf_simple_array (buf, bufsize, is, num, subtype, DDS_OP_FLAGS (insn)))
        return NULL;
      return ops + 2 + bound_op;
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK: {
      if (!prtf_simple_array (buf, bufsize, is, num, subtype, DDS_OP_FLAGS (insn)))
        return NULL;
      const uint32_t *ret_ops = ops + 2 + bound_op;
      if (subtype == DDS_SOP_VAL_BMK)
        ret_ops += 2;
      else if (subtype == DDS_SOP_VAL_BST || subtype == DDS_SOP_VAL_BWSTR || subtype == DDS_SOP_VAL_ENU)
        ret_ops++;
      return ret_ops;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
      uint32_t const * const jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
      bool cont = prtf (buf, bufsize, "{");
      for (uint32_t i = 0; cont && i < num; i++)
      {
        if (i > 0)
          if (!prtf (buf, bufsize, ","))
            return NULL;
        if (dds_stream_print_sample1 (buf, bufsize, is, jsr_ops, subtype == DDS_SOP_VAL_STU, key_scope_for_type (subtype), cdr_kind) == NULL)
          return NULL;
      }
      if (!prtf (buf, bufsize, "}"))
        return NULL;
      return ops + (jmp ? jmp : (4 + bound_op)); /* FIXME: why would jmp be 0? */
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_arr (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  if (is_dheader_needed (subtype, is->m_xcdr_version))
    (void) dds_is_get4 (is);
  const uint32_t num = ops[2];
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_WCHAR:
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK: case DDS_SOP_VAL_16BY: {
      if (!prtf_simple_array (buf, bufsize, is, num, subtype, DDS_OP_FLAGS (insn)))
        return NULL;
      const uint32_t *ret_ops = ops + 3;
      if (subtype == DDS_SOP_VAL_BST || subtype == DDS_SOP_VAL_BWSTR || subtype == DDS_SOP_VAL_BMK)
        ret_ops += 2;
      else if (subtype == DDS_SOP_VAL_ENU)
        ret_ops++;
      return ret_ops;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      if (!prtf (buf, bufsize, "{"))
        return NULL;
      for (uint32_t i = 0; i < num; i++)
      {
        if (i > 0)
          if (!prtf (buf, bufsize, ","))
            return NULL;
        if (dds_stream_print_sample1 (buf, bufsize, is, jsr_ops, subtype == DDS_SOP_VAL_STU, key_scope_for_type (subtype), cdr_kind) == NULL)
          return NULL;
      }
      if (!prtf (buf, bufsize, "}"))
        return NULL;
      return ops + (jmp ? jmp : 5);
    }
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported */
      break;
    }
  }
  return NULL;
}

ddsrt_attribute_warn_unused_result
static bool prtf_union_case_value (char **buf, size_t *bufsize, dds_istream_t *is, uint32_t const * const jeq_op, enum cdr_data_kind cdr_kind)
{
  const enum dds_stream_typecode valtype = DDS_JEQ_TYPE (jeq_op[0]);
  switch (valtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_ENU:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      return prtf_simple (buf, bufsize, is, valtype, DDS_OP_FLAGS (jeq_op[0]));
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_BMK:
      return dds_stream_print_sample1 (buf, bufsize, is, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), valtype == DDS_SOP_VAL_STU, key_scope_for_type (valtype), cdr_kind) != NULL;
    case DDS_SOP_VAL_EXT: {
      abort (); /* not supported, use UNI instead */
      break;
    }
  }
  return false;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_mutable_uni_xcdr2 (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  const uint32_t pl_sz = dds_is_get4 (is);
  const uint32_t pl_end = is->m_index + pl_sz;
  dds_istream_t is1 = *is;
  is1.m_size = pl_end;

  uint32_t m_id, next_off;
  (void) stream_read_xcdr2_mmember_header (&is1, &m_id, &next_off);
  dds_istream_t disc_is = is1;
  disc_is.m_size = next_off;
  const uint64_t disc = read_union_discriminant (&disc_is, insn);
  uint32_t const * const jeq_op = find_union_case (ops, disc);
  if (!prtf (buf, bufsize, "%"PRIu64":", disc))
    return NULL;
  is1.m_index = next_off;
  ops += DDS_OP_ADR_JMP (ops[3]);

  if (union_has_serialized_case (insn, cdr_kind) && is1.m_index < pl_end)
  {
    (void) stream_read_xcdr2_mmember_header (&is1, &m_id, &next_off);
    dds_istream_t member_is = is1;
    member_is.m_size = next_off;
    if (jeq_op && !prtf_union_case_value (buf, bufsize, &member_is, jeq_op, cdr_kind))
      return NULL;
    is1.m_index = next_off;
  }

  is->m_index = pl_end;
  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_mutable_uni_xcdr1 (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  uint32_t param_mid, param_len;
  const bool have_disc = stream_read_xcdr1_paramheader (is, &param_mid, &param_len);
  assert (have_disc);
  assert (param_mid == 0);
  (void) have_disc;
  dds_istream_t disc_is = *is;
  disc_is.m_buffer += disc_is.m_index;
  disc_is.m_index = 0;
  disc_is.m_size = param_len;
  const uint64_t disc = read_union_discriminant (&disc_is, insn);
  uint32_t const * const jeq_op = find_union_case (ops, disc);
  if (!prtf (buf, bufsize, "%"PRIu64":", disc))
    return NULL;
  is->m_index += param_len;
  ops += DDS_OP_ADR_JMP (ops[3]);

  if (stream_read_xcdr1_paramheader (is, &param_mid, &param_len))
  {
    dds_istream_t member_is = *is;
    member_is.m_buffer += member_is.m_index;
    member_is.m_index = 0;
    member_is.m_size = param_len;
    if (union_has_serialized_case (insn, cdr_kind) && jeq_op && !prtf_union_case_value (buf, bufsize, &member_is, jeq_op, cdr_kind))
      return NULL;
    is->m_index += param_len;
    const bool have_extra_member = stream_read_xcdr1_paramheader (is, &param_mid, &param_len);
    assert (!have_extra_member);
    (void) have_extra_member;
  }
  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_uni (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, uint32_t insn, bool mutable_union, enum cdr_data_kind cdr_kind)
{
  if (mutable_union)
  {
    if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
      return prtf_mutable_uni_xcdr2 (buf, bufsize, is, ops, insn, cdr_kind);
    else
      return prtf_mutable_uni_xcdr1 (buf, bufsize, is, ops, insn, cdr_kind);
  }

  const uint64_t disc = read_union_discriminant (is, insn);
  uint32_t const * const jeq_op = find_union_case (ops, disc);
  if (!prtf (buf, bufsize, "%"PRIu64":", disc))
    return NULL;
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (!union_has_serialized_case (insn, cdr_kind))
    return ops;
  if (jeq_op && !prtf_union_case_value (buf, bufsize, is, jeq_op, cdr_kind))
    return NULL;
  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t * dds_stream_print_adr (char **buf, size_t *bufsize, uint32_t insn, dds_istream_t *is, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
{
  if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);

  dds_istream_t is1 = *is;
  uint32_t param_len = 0;
  if (op_type_optional (insn) && scope != CDR_PL_MEMBER)
  {
    if (!stream_is_member_present (&is1, &param_len))
    {
      if (!prtf (buf, bufsize, "NULL"))
        return NULL;
      is->m_index = is1.m_index + param_len; // param_len is 0 for XCDR2
      return dds_stream_skip_adr_insns (insn, ops);
    }
    if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
    {
      // increase istream index for member header
      is->m_index = is1.m_index;

      // Move buffer in temporary istream `is1` to start of parameter value and
      // set size to param length, so that alignment is reset to 0
      is1.m_buffer += is1.m_index;
      is1.m_index = 0;
      is1.m_size = param_len;
    }
  }

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
      if (!prtf_simple (buf, bufsize, &is1, DDS_OP_TYPE (insn), DDS_OP_FLAGS (insn)))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      if (!prtf_simple (buf, bufsize, &is1, DDS_OP_TYPE (insn), DDS_OP_FLAGS (insn)))
        return NULL;
      ops += 3 + (DDS_OP_TYPE (insn) == DDS_SOP_VAL_BMK ? 1 : 0);
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
      ops = prtf_seq (buf, bufsize, &is1, ops, insn, cdr_kind);
      break;
    case DDS_SOP_VAL_ARR:
      ops = prtf_arr (buf, bufsize, &is1, ops, insn, cdr_kind);
      break;
    case DDS_SOP_VAL_UNI:
      ops = prtf_uni (buf, bufsize, &is1, ops, insn, false, cdr_kind);
      break;
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);
      /* skip DLC instruction for base type, DHEADER is not in the data for base types */
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;
      if (dds_stream_print_sample1 (buf, bufsize, &is1, jsr_ops, true, key_scope_for_value (cdr_kind, jsr_ops), cdr_kind) == NULL)
        return NULL;
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU:
      abort (); /* op type STU only supported as subtype */
      break;
  }

  if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 && op_type_optional (insn) && scope != CDR_PL_MEMBER)
    is->m_index += param_len;
  else
    is->m_index = is1.m_index;

  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_delimited_impl (char **buf, size_t *bufsize, uint32_t delimited_sz, dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  uint32_t delimited_offs = is->m_index, insn;
  bool needs_comma = false;
  ops++;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    if (needs_comma)
      if (!prtf (buf, bufsize, ","))
        return NULL;
    needs_comma = true;
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        /* skip fields that are not in serialized data for appendable type */
        if ((ops = (is->m_index - delimited_offs < delimited_sz) ? dds_stream_print_adr (buf, bufsize, insn, is, ops, scope, cdr_kind) : dds_stream_skip_adr_insns (insn, ops)) == NULL)
          return NULL;
        break;
      case DDS_SOP_JSR:
        if (dds_stream_print_sample1 (buf, bufsize, is, ops + DDS_OP_JUMP (insn), false, scope, cdr_kind) == NULL)
          return NULL;
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_DLC: case DDS_SOP_PLC: case DDS_SOP_PLM: case DDS_SOP_MID: {
        abort ();
        break;
      }
    }
  }
  /* Skip remainder of serialized data for this appendable type */
  if (delimited_sz > is->m_index - delimited_offs)
    is->m_index += delimited_sz - (is->m_index - delimited_offs);
  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_delimited (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  assert (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2);
  uint32_t delimited_sz = dds_is_get4 (is);
  if (!prtf (buf, bufsize, "<%"PRIu32">", delimited_sz))
    return NULL;
  return prtf_delimited_impl (buf, bufsize, delimited_sz, is, ops, cdr_kind, scope);
}

ddsrt_attribute_warn_unused_result
static bool prtf_plm (char **buf, size_t *bufsize, dds_istream_t *is, uint32_t m_id, const uint32_t *ops, enum cdr_data_kind cdr_kind, bool *found)
{
  uint32_t insn, ops_csr = 0;
  bool cont = true;
  while (cont && !*found && (insn = ops[ops_csr]) != DDS_OP_RTS)
  {
    assert (DDS_OP (insn) == DDS_OP_PLM);
    uint32_t flags = DDS_PLM_FLAGS (insn);
    const uint32_t *plm_ops = ops + ops_csr + DDS_OP_ADR_PLM (insn);
    if (flags & DDS_OP_FLAG_BASE)
    {
      assert (DDS_OP (plm_ops[0]) == DDS_OP_PLC);
      plm_ops++; /* skip PLC to go to first PLM from base type */
      cont = prtf_plm (buf, bufsize, is, m_id, plm_ops, cdr_kind, found);
    }
    else if (ops[ops_csr + 1] == m_id)
    {
      *found = true;
      cont = (dds_stream_print_sample1 (buf, bufsize, is, plm_ops, true, CDR_PL_MEMBER, cdr_kind) != NULL);
      break;
    }
    ops_csr += 2;
  }
  return cont;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_xcdr1_pl (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  uint32_t param_mid, param_len;
  while (stream_read_xcdr1_paramheader (is, &param_mid, &param_len))
  {
    // Move buffer in temporary istream `is1` to start of parameter value and
    // set size to param length, so that alignment is reset to 0
    dds_istream_t is1 = *is;
    is1.m_buffer += is1.m_index;
    is1.m_index = 0;
    is1.m_size = param_len;

    /* find member and deserialize; skip if not found */
    bool found = false;
    if (!prtf_plm (buf, bufsize, &is1, param_mid, ops, cdr_kind, &found))
      return NULL;
    is->m_index += param_len;
  }

  /* skip all PLM-memberid pairs */
  while (ops[0] != DDS_OP_RTS)
    ops += 2;

  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_xcdr2_pl (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  uint32_t pl_sz = dds_is_get4 (is), pl_offs = is->m_index;
  if (!prtf (buf, bufsize, "pl:%"PRIu32, pl_sz))
    return NULL;

  while (is->m_index - pl_offs < pl_sz)
  {
    /* read emheader and next_int */
    uint32_t em_hdr = dds_is_get4 (is);
    uint32_t lc = EMHEADER_LENGTH_CODE (em_hdr), m_id = EMHEADER_MEMBERID (em_hdr), msz;
    if (!prtf (buf, bufsize, ",lc:%"PRIu32",m:%"PRIu32",", lc, m_id))
      return NULL;
    switch (lc)
    {
      case LENGTH_CODE_1B: case LENGTH_CODE_2B: case LENGTH_CODE_4B: case LENGTH_CODE_8B:
        msz = 1u << lc;
        break;
      case LENGTH_CODE_NEXTINT:
        msz = dds_is_get4 (is); /* next-int */
        break;
      case LENGTH_CODE_ALSO_NEXTINT: case LENGTH_CODE_ALSO_NEXTINT4: case LENGTH_CODE_ALSO_NEXTINT8:
        msz = dds_is_peek4 (is); /* length is part of serialized data */
        if (lc > LENGTH_CODE_ALSO_NEXTINT)
          msz <<= (lc - 4);
        break;
      default:
        abort ();
        break;
    }

#ifndef NDEBUG
    /* next field starts here (length embedded in member does not include it's own 4 bytes): */
    const uint32_t next_off = is->m_index + msz + ((lc >= LENGTH_CODE_ALSO_NEXTINT) ? 4 : 0);
#endif
    /* find member and deserialize */
    bool found = false;
    if (!prtf_plm (buf, bufsize, is, m_id, ops, cdr_kind, &found))
      return NULL;
    if (!found)
    {
      is->m_index += msz;
      if (lc >= LENGTH_CODE_ALSO_NEXTINT)
        is->m_index += 4; /* length embedded in member does not include it's own 4 bytes */
    }
    assert (is->m_index == next_off);
  }

  /* skip all PLM-memberid pairs */
  while (ops[0] != DDS_OP_RTS)
    ops += 2;

  return ops;
}

ddsrt_attribute_warn_unused_result
static const uint32_t *prtf_plc (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  if (op_is_union_adr (*ops))
  {
    if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (*ops, scope))
      return dds_stream_skip_adr_insns (*ops, ops);
    return prtf_uni (buf, bufsize, is, ops, *ops, true, cdr_kind);
  }
  else if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return prtf_xcdr2_pl (buf, bufsize, is, ops, cdr_kind);
  else
    return prtf_xcdr1_pl (buf, bufsize, is, ops, cdr_kind);
}

ddsrt_attribute_warn_unused_result
static const uint32_t * dds_stream_print_sample1 (char **buf, size_t *bufsize, dds_istream_t *is, const uint32_t *ops, bool add_braces, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
{
  uint32_t insn;
  bool needs_comma = false;
  if (add_braces)
    if (!prtf (buf, bufsize, "{"))
      return NULL;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    if (needs_comma)
      if (!prtf (buf, bufsize, ","))
        return NULL;
    needs_comma = true;
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_print_adr (buf, bufsize, insn, is, ops, scope, cdr_kind);
        break;
      case DDS_SOP_JSR:
        if (dds_stream_print_sample1 (buf, bufsize, is, ops + DDS_OP_JUMP (insn), true, scope, cdr_kind) == NULL)
          return NULL;
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        if (is->m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          ops = prtf_delimited (buf, bufsize, is, ops, cdr_kind, delimited_scope (scope));
        else
          ops = prtf_delimited_impl (buf, bufsize, is->m_size, is, ops, cdr_kind, delimited_scope (scope));
        break;
      case DDS_SOP_PLC:
        ops = prtf_plc (buf, bufsize, is, ops + 1, cdr_kind, scope);
        break;
    }
  }
  if (add_braces)
    if (!prtf (buf, bufsize, "}"))
      return NULL;
  return ops;
}

#include "dds/ddsrt/misc.h"

size_t dds_stream_print_sample (dds_istream_t *is, const struct dds_cdrstream_desc *desc, char *buf, size_t size)
{
  DDSRT_WARNING_GNUC_OFF (unused-result)
  (void) dds_stream_print_sample1 (&buf, &size, is, desc->ops.ops, true, CDR_FIELDS, CDR_KIND_DATA);
  DDSRT_WARNING_GNUC_ON (unused-result)
  return size;
}

size_t dds_stream_print_key (dds_istream_t *is, const struct dds_cdrstream_desc *desc, char *buf, size_t size)
{
  if (desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, &dds_cdrstream_default_allocator))
      return 0;
    const size_t ret = dds_stream_print_key (is, &tmp, buf, size);
    fini_standalone_keys (&tmp, &dds_cdrstream_default_allocator);
    return ret;
  }
  DDSRT_WARNING_GNUC_OFF (unused-result)
  (void) prtf (&buf, &size, ":k:{");
  if (!key_sample_is_empty (desc))
    (void) dds_stream_print_sample1 (&buf, &size, is, desc->ops.ops, true, CDR_FIELDS, CDR_KIND_KEY);
  else
    (void) prtf (&buf, &size, "{}");
  (void) prtf (&buf, &size, "}");
  DDSRT_WARNING_GNUC_ON (unused-result)
  return size;
}

static uint32_t dds_stream_countops_info (const uint32_t *ops, uint32_t nkeys, const dds_key_descriptor_t *keys, struct dds_cdrstream_ops_info *info)
{
  dds_stream_get_ops_info (ops, info);
  /* Key offsets of a malformed descriptor can't be trusted. */
  for (uint32_t n = 0; info->ops_valid && n < nkeys; n++)
    dds_stream_countops_keyoffset (ops, keys[n].m_offset, &info->ops_end);
  return (uint32_t) (info->ops_end - ops);
}

uint32_t dds_stream_countops (const uint32_t *ops, uint32_t nkeys, const dds_key_descriptor_t *keys)
{
  struct dds_cdrstream_ops_info info;
  return dds_stream_countops_info (ops, nkeys, keys, &info);
}

uint32_t dds_stream_supported_data_representations (const uint32_t *ops)
{
  struct dds_cdrstream_ops_info info;
  dds_stream_get_ops_info (ops, &info);
  return info.supported_data_representations;
}

/* Gets the extensibility of the top-level type for a topic, by inspecting the serializer ops */
bool dds_stream_extensibility (const uint32_t *ops, enum dds_cdr_type_extensibility *ext)
{
  uint32_t insn;

  assert (ext);
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        *ext = DDS_CDR_TYPE_EXT_FINAL;
        return true;
      case DDS_SOP_JSR:
        if (DDS_OP_JUMP (insn) > 0)
          return dds_stream_extensibility (ops + DDS_OP_JUMP (insn), ext);
        return false;
      case DDS_SOP_DLC:
        *ext = DDS_CDR_TYPE_EXT_APPENDABLE;
        return true;
      case DDS_SOP_PLC:
        *ext = DDS_CDR_TYPE_EXT_MUTABLE;
        return true;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        return false;
    }
    /* An unknown opcode would never advance. */
    return false;
  }
  /* A final empty aggregate has no ADR/DLC/PLC instruction before RTS. */
  *ext = DDS_CDR_TYPE_EXT_FINAL;
  return true;
}

dds_data_type_properties_t dds_stream_data_types (const uint32_t *ops)
{
  struct dds_cdrstream_ops_info info;
  dds_stream_get_ops_info (ops, &info);
  return info.data_types;
}

// Calculate key size

static uint32_t add_to_key_size_impl (uint32_t keysize, uint32_t field_size, uint32_t field_dims, uint32_t field_align, uint32_t max_align)
{
  uint32_t sz = keysize;
  if (field_align > max_align)
    field_align = max_align;
  if (sz % field_align)
    sz += field_align - (sz % field_align);
  const uint64_t end = sz + (uint64_t) field_size * field_dims;
  return end > DDS_FIXED_KEY_MAX_SIZE ? DDS_FIXED_KEY_MAX_SIZE + 1 : (uint32_t) end;
}

static void add_to_key_size_xcdrv1 (struct key_props *k, uint32_t field_size, uint32_t field_dims, uint32_t field_align)
{
  k->sz_xcdrv1 = add_to_key_size_impl (k->sz_xcdrv1, field_size, field_dims, field_align, XCDR1_MAX_ALIGN);
}

static void add_to_key_size_xcdrv2 (struct key_props *k, uint32_t field_size, uint32_t field_dims, uint32_t field_align)
{
  k->sz_xcdrv2 = add_to_key_size_impl (k->sz_xcdrv2, field_size, field_dims, field_align, XCDR2_MAX_ALIGN);
}

static bool key_props_supports_xcdr1 (const struct key_props *k)
{
  return (k->supported_data_representations & XCDR1_REP) != 0;
}

static void add_to_key_size (struct key_props *k, uint32_t field_size, uint32_t field_dims, uint32_t field_align)
{
  if (key_props_supports_xcdr1 (k))
    add_to_key_size_xcdrv1 (k, field_size, field_dims, field_align);
  add_to_key_size_xcdrv2 (k, field_size, field_dims, field_align);
}

static void set_key_size_unbounded (struct key_props *k)
{
  if (key_props_supports_xcdr1 (k))
    k->sz_xcdrv1 = DDS_FIXED_KEY_MAX_SIZE + 1;
  k->sz_xcdrv2 = DDS_FIXED_KEY_MAX_SIZE + 1;
}

static void add_key_size_for_elements (struct key_props *k, const uint32_t *element_ops, uint32_t bound, enum dds_stream_typecode type)
{
  const struct key_size_path path = { .element_ops = element_ops, .parent = k->path };
  for (const struct key_size_path *p = path.parent; p != NULL; p = p->parent)
  {
    if (p->element_ops == element_ops)
    {
      /* A recursive collection can add another level at any depth. */
      set_key_size_unbounded (k);
      return;
    }
  }

  k->path = &path;
  for (uint32_t i = 0; i < bound; i++)
  {
    const uint32_t sz1 = k->sz_xcdrv1, sz2 = k->sz_xcdrv2;
    (void) dds_stream_key_size (element_ops, k, key_scope_for_type (type));
    /* Once the sizes stop changing, further elements have the same effect.
       This covers both an empty key projection and a saturated size. */
    if (k->sz_xcdrv1 == sz1 && k->sz_xcdrv2 == sz2)
      break;
  }
  k->path = path.parent;
}

static void add_keyholder_layout (struct keyholder_builder *builder, const uint32_t *ops, enum keyholder_id_policy id_policy);

static const uint32_t *dds_stream_key_size_collection (const uint32_t *ops, uint32_t insn, struct key_props *k)
{
  const enum dds_stream_typecode type = DDS_OP_TYPE (insn);
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  assert (type == DDS_SOP_VAL_ARR || type == DDS_SOP_VAL_BSQ || type == DDS_SOP_VAL_SEQ);
  /* For an unbounded sequence, this many elements suffice to exceed the
     fixed-key limit whenever each element contributes at least one byte. */
  const uint32_t bound = type == DDS_SOP_VAL_SEQ ? DDS_FIXED_KEY_MAX_SIZE + 1 : ops[2];

  if (is_dheader_needed (subtype, DDSI_RTPS_CDR_ENC_VERSION_2))
    add_to_key_size_xcdrv2 (k, 4, 1, 4);
  if (type != DDS_SOP_VAL_ARR)
    add_to_key_size (k, 4, 1, 4); // sequence length

  switch (subtype)
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: {
      const uint32_t elem_size = get_primitive_size (subtype);
      add_to_key_size (k, elem_size, bound, elem_size);
      break;
    }
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK: {
      const uint32_t elem_size = DDS_OP_TYPE_SZ (insn);
      add_to_key_size (k, elem_size, bound, elem_size);
      break;
    }
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
      set_key_size_unbounded (k);
      break;
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: {
      /* For strings the length prefix alone contributes four bytes per element. */
      if (bound > DDS_FIXED_KEY_MAX_SIZE / 4)
        set_key_size_unbounded (k);
      else
      {
        assert (type != DDS_SOP_VAL_SEQ);
        const uint32_t sz = type == DDS_SOP_VAL_ARR ? ops[4] : ops[3];
        assert (sz > 0);
        for (uint32_t i = 0; i < bound; i++)
        {
          add_to_key_size (k, 4, 1, 4);
          if (subtype == DDS_SOP_VAL_BST)
            add_to_key_size (k, 1, sz, 1);
          else
            add_to_key_size (k, 2, sz - 1, 2); // terminating wide NUL is not on the wire
        }
      }
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t insn_op = type == DDS_SOP_VAL_BSQ ? 4 : 3;
      const uint32_t *element_ops = ops + DDS_OP_ADR_JSR (ops[insn_op]);
      if (k->builder && subtype == DDS_SOP_VAL_STU)
        add_keyholder_layout (k->builder, element_ops, DDS_CDR_KEYHOLDER_ALLOW_MISSING_IDS);
      add_key_size_for_elements (k, element_ops, bound, subtype);
      break;
    }
    case DDS_SOP_VAL_EXT:
      abort (); /* not supported */
  }
  return dds_stream_skip_adr_insns (insn, ops);
}

/* A union arm can reach a struct directly or through nested collections. */
static const uint32_t *keyholder_struct_type (enum dds_stream_typecode type, const uint32_t *ops)
{
  while (type == DDS_SOP_VAL_ARR || type == DDS_SOP_VAL_SEQ || type == DDS_SOP_VAL_BSQ)
  {
    const uint32_t jsr_idx = type == DDS_SOP_VAL_BSQ ? 4 : 3;
    type = DDS_OP_SUBTYPE (*ops);
    switch (type)
    {
      case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_STU:
        ops += DDS_OP_ADR_JSR (ops[jsr_idx]);
        break;
      default:
        return NULL;
    }
  }
  return type == DDS_SOP_VAL_STU ? ops : NULL;
}

static void add_key_size_for_union_cases (struct key_props *k, const uint32_t *ops, bool mutable_union)
{
  /* Each alternative starts at the same offset after the discriminator.
     Keep the largest attainable offset independently for each encoding. */
  if (mutable_union)
  {
    add_to_key_size_xcdrv1 (k, 4, 3, 4); /* extended parameter header */
    add_to_key_size_xcdrv2 (k, 4, 2, 4); /* EMHEADER + NEXTINT */
  }
  const uint32_t start1 = k->sz_xcdrv1, start2 = k->sz_xcdrv2;
  uint32_t max1 = start1, max2 = start2;
  const uint32_t *jeq = ops + DDS_OP_ADR_JSR (ops[3]);
  for (uint32_t i = 0; i < ops[2]; i++)
  {
    k->sz_xcdrv1 = start1;
    k->sz_xcdrv2 = start2;
    const enum dds_stream_typecode type = DDS_JEQ_TYPE (jeq[0]);
    switch (type)
    {
      case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY:
      case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY: case DDS_SOP_VAL_WCHAR: {
        const uint32_t sz = get_primitive_size (type);
        add_to_key_size (k, sz, 1, sz);
        break;
      }
      case DDS_SOP_VAL_ENU: {
        const uint32_t sz = DDS_OP_TYPE_SZ (jeq[0]);
        add_to_key_size (k, sz, 1, sz);
        break;
      }
      case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
        set_key_size_unbounded (k);
        break;
      case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR: case DDS_SOP_VAL_BMK:
      case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR:
      case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
        const uint32_t *value_ops = jeq + DDS_OP_ADR_JSR (jeq[0]);
        if (k->builder && k->builder->ret == DDS_RETCODE_OK)
        {
          const uint32_t *struct_ops = keyholder_struct_type (type, value_ops);
          if (struct_ops)
            add_keyholder_layout (k->builder, struct_ops, DDS_CDR_KEYHOLDER_REQUIRE_IDS);
        }
        /* Alignment depends on the incoming sizes. Both are capped at 17.
           The remaining key properties accumulate over the whole pass. */
        struct union_arm_visit visit = { .ops = value_ops, .context = ((uint32_t) type << 16) | (start1 << 8) | start2 };
        struct ddsrt_ehh *cache = union_arm_cache (&k->union_arms, ops[2]);
        const struct union_arm_visit *prior = cache ? ddsrt_ehh_lookup (cache, &visit) : NULL;
        if (prior)
        {
          k->sz_xcdrv1 = prior->end1;
          k->sz_xcdrv2 = prior->end2;
        }
        else
        {
          add_key_size_for_elements (k, value_ops, 1, type);
          if (cache)
          {
            visit.end1 = k->sz_xcdrv1;
            visit.end2 = k->sz_xcdrv2;
            (void) ddsrt_ehh_add (cache, &visit);
          }
        }
        break;
      }
      case DDS_SOP_VAL_EXT:
        abort (); /* not supported as a union case */
    }
    if (k->sz_xcdrv1 > max1)
      max1 = k->sz_xcdrv1;
    if (k->sz_xcdrv2 > max2)
      max2 = k->sz_xcdrv2;
    jeq += DDS_OP (jeq[0]) == DDS_OP_JEQ ? 3 : 4;
  }
  k->sz_xcdrv1 = max1;
  k->sz_xcdrv2 = max2;
}

static const uint32_t *dds_stream_key_size_adr (const uint32_t *ops, uint32_t insn, struct key_props *k, bool mutable_union, enum cdr_member_scope scope)
{
  if (!member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);

  if (DDS_OP_TYPE (insn) != DDS_SOP_VAL_EXT)
    k->has_key_leaf = true;

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY: {
      const uint32_t sz = get_primitive_size (DDS_OP_TYPE (insn));
      add_to_key_size (k, sz, 1, sz);
      ops += 2;
      break;
    }
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_WSTR:
      set_key_size_unbounded (k);
      ops += 2;
      break;
    case DDS_SOP_VAL_BST: {
      const uint32_t sz = ops[2];
      add_to_key_size (k, 4, 1, 4);
      add_to_key_size (k, 1, sz, 1);
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_BWSTR: {
      const uint32_t sz = ops[2];
      assert (sz > 0); // terminating L'\0' not on wire
      add_to_key_size (k, 4, 1, 4);
      add_to_key_size (k, 2, sz - 1, 2);
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
      k->is_sequence = true;
      ops = dds_stream_key_size_collection (ops, insn, k);
      break;
    case DDS_SOP_VAL_ARR: {
      const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
      if (!(is_primitive_or_enum_or_bitmask_type (subtype)))
        k->is_array_nonprim = true;
      ops = dds_stream_key_size_collection (ops, insn, k);
      break;
    }
    case DDS_SOP_VAL_UNI:
      k->is_union = true;
      if (mutable_union)
      {
        k->is_mutable = true;
        add_to_key_size_xcdrv1 (k, 4, 3, 4); /* extended parameter header */
        add_to_key_size_xcdrv2 (k, 4, 3, 4); /* DHEADER + EMHEADER + NEXTINT */
      }
      {
        const uint32_t sz = get_union_discriminant_size (insn);
        add_to_key_size (k, sz, 1, sz);
      }
      if (!(insn & DDS_OP_FLAG_KEY))
        add_key_size_for_union_cases (k, ops, mutable_union);
      if (mutable_union)
        add_to_key_size_xcdrv1 (k, 4, 1, 4); /* sentinel */
      ops = dds_stream_skip_adr_insns (insn, ops);
      break;
    case DDS_SOP_VAL_ENU: {
      const uint32_t sz = DDS_OP_TYPE_SZ (insn);
      add_to_key_size (k, sz, 1, sz);
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_BMK: {
      const uint32_t sz = DDS_OP_TYPE_SZ (insn);
      add_to_key_size (k, sz, 1, sz);
      ops += 4;
      break;
    }
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);

      /* skip DLC instruction for base type, handle as if it is final because the base type's
         members follow the derived types members without an extra DHEADER */
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;

      const bool prev_has_key_leaf = k->has_key_leaf;
      k->has_key_leaf = false;
      (void) dds_stream_key_size (jsr_ops, k, key_scope_for_value (CDR_KIND_KEY, jsr_ops));
      if (!k->has_key_leaf && op_type_external (insn) && k->builder && k->path == NULL)
        k->builder->table->has_empty_key_external = true;
      k->has_key_leaf |= prev_has_key_leaf;
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU: abort(); break; /* op type STU only supported as subtype */
  }
  return ops;
}

static const uint32_t *dds_stream_key_size_delimited (const uint32_t *ops, struct key_props *k, enum cdr_member_scope scope)
{
  // DLC op
  ops++;

  // dheader
  add_to_key_size_xcdrv2 (k, 4, 1, 4);

  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR: {
        ops = dds_stream_key_size_adr (ops, insn, k, false, scope);
        break;
      }
      case DDS_SOP_JSR: {
        (void) dds_stream_key_size (ops + DDS_OP_JUMP (insn), k, scope);
        ops++;
        break;
      }
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_DLC: case DDS_SOP_PLC: case DDS_SOP_PLM: case DDS_SOP_MID: {
        abort ();
        break;
      }
    }
  }
  return ops;
}

static bool dds_stream_key_size_pl_member (const uint32_t *ops, struct key_props *k)
{
  const uint32_t *member_ops = plc_unwrap_union_member (ops);
  uint32_t flags = DDS_OP_FLAGS (member_ops[0]);
  bool is_key = flags & DDS_OP_FLAG_KEY;
  if (!is_key)
    return true;

  // XCDR1 parameter header (extended) - as long as we don't write the short
  // header, there is no need to take the alignment rules for PL-XCDR1 into
  // account, because the extended header followed by the key value and the
  // parameter list-end don't fit into 16 bytes, and the key size will be
  // set to DDS_FIXED_KEY_MAX_SIZE
  add_to_key_size_xcdrv1 (k, 4, 3, 4);

  // XCDR2 member header
  uint32_t lc = get_length_code (ops);
  assert (lc <= LENGTH_CODE_ALSO_NEXTINT8);
  add_to_key_size_xcdrv2 (k, 4, 1, 4);
  if (lc == LENGTH_CODE_NEXTINT)
    add_to_key_size_xcdrv2 (k, 4, 1, 4);

  return dds_stream_key_size (ops, k, CDR_PL_MEMBER);
}

static const uint32_t *dds_stream_key_size_pl_memberlist (const uint32_t *ops, struct key_props *k)
{
  uint32_t insn;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_PLM: {
        uint32_t flags = DDS_PLM_FLAGS (insn);
        const uint32_t *plm_ops = ops + DDS_OP_ADR_PLM (insn);
        if (flags & DDS_OP_FLAG_BASE)
        {
          assert (plm_ops[0] == DDS_OP_PLC);
          plm_ops++; /* skip PLC op to go to first PLM for the base type */
          if (!dds_stream_key_size_pl_memberlist (plm_ops, k))
            return NULL;
        }
        else
        {
          if (!dds_stream_key_size_pl_member (plm_ops, k))
            return NULL;
        }
        ops += 2;
        break;
      }
      default:
        abort (); /* other ops not supported at this point */
        break;
    }
  }
  return ops;
}

static const uint32_t *dds_stream_key_size_pl (const uint32_t *ops, struct key_props *k)
{
  // add dheader size for XCDR2
  add_to_key_size_xcdrv2 (k, 4, 1, 4);

  // add members
  ops = dds_stream_key_size_pl_memberlist (ops, k);

  // add parameter-list end for XCDR1
  add_to_key_size_xcdrv1 (k, 4, 1, 4);

  return ops;
}

static const uint32_t *dds_stream_key_size_plc (const uint32_t *ops, struct key_props *k, enum cdr_member_scope scope)
{
  k->is_mutable = true;
  if (op_is_union_adr (*ops))
    return dds_stream_key_size_adr (ops, *ops, k, true, scope);
  else
    return dds_stream_key_size_pl (ops, k);
}

static void dds_stream_key_size_prim_op (const uint32_t *ops, uint16_t key_offset_count, const uint32_t * key_offset_insn, struct key_props *k)
{
  const uint32_t insn = *ops;
  assert (DDS_OP (insn) == DDS_OP_ADR && ((insn & DDS_OP_FLAG_KEY) || op_is_union_adr (insn)));
  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN: case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_WCHAR: case DDS_SOP_VAL_16BY:
    case DDS_SOP_VAL_STR: case DDS_SOP_VAL_BST:
    case DDS_SOP_VAL_WSTR: case DDS_SOP_VAL_BWSTR:
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ:
    case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI:
    case DDS_SOP_VAL_ENU: case DDS_SOP_VAL_BMK:
      (void) dds_stream_key_size_adr (ops, insn, k, false, key_scope_for_type (DDS_OP_TYPE (insn)));
      break;
    case DDS_SOP_VAL_EXT: {
      assert (key_offset_count > 0);
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]) + *key_offset_insn;
      dds_stream_key_size_prim_op (jsr_ops, --key_offset_count, ++key_offset_insn, k);
      break;
    }
    case DDS_SOP_VAL_STU: abort(); break; /* op type STU only supported as subtype */
  }
}

static void dds_stream_key_size_keyhash (struct dds_cdrstream_desc *desc, struct key_props *k)
{
  /* Serialized key for getting a key-hash has fields in member-id order and forces all
     aggregated types to final extensibility, so we can skip to the dheaders and member
     headers */
  for (uint32_t i = 0; i < desc->keys.nkeys; i++)
  {
    uint32_t const * const op = desc->ops.ops + desc->keys.keys[i].ops_offs; // use keys in member-id order
    switch (DDS_OP (*op))
    {
      case DDS_SOP_KOF: {
        uint16_t n_offs = DDS_OP_LENGTH (*op);
        assert (n_offs > 0);
        dds_stream_key_size_prim_op (desc->ops.ops + op[1], --n_offs, op + 2, k);
        break;
      }
      case DDS_SOP_ADR: {
        dds_stream_key_size_prim_op (op, 0, NULL, k);
        break;
      }
      default:
        abort ();
        break;
    }
  }
}

static const uint32_t *dds_stream_key_size (const uint32_t *ops, struct key_props *k, enum cdr_member_scope scope)
{
  if (k->mid_table)
  {
    const uint32_t *body = keyhash_union_body (ops);
    k->stripped_union_header |= body != ops;
    ops = body;
    const struct dds_cdrstream_keyholder_layout *layout = keyholder_layout (k->mid_table, ops);
    if (layout != NULL)
    {
      for (uint32_t i = 0; i < layout->n; i++)
      {
        const uint32_t *op = layout->members[i].op;
        (void) dds_stream_key_size_adr (op, *op, k, false, CDR_FIELDS);
      }
      return layout->end;
    }
  }
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_key_size_adr (ops, insn, k, false, scope);
        break;
      case DDS_SOP_JSR:
        (void) dds_stream_key_size (ops + DDS_OP_JUMP (insn), k, scope);
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        k->is_appendable = true;
        ops = dds_stream_key_size_delimited (ops, k, scope);
        break;
      case DDS_SOP_PLC:
        ops = dds_stream_key_size_plc (ops + 1, k, scope);
        break;
    }
  }
  return ops;
}

static uint32_t dds_stream_descriptor_flags_impl (struct dds_cdrstream_desc *desc, uint32_t flagset, uint32_t *keysz_xcdrv1,
    uint32_t *keysz_xcdrv2, const struct dds_cdrstream_ops_info *ops_info, struct keyholder_builder *builder)
{
  if (keysz_xcdrv1 != NULL)
    *keysz_xcdrv1 = 0;
  if (keysz_xcdrv2 != NULL)
    *keysz_xcdrv2 = 0;

  struct dds_cdrstream_ops_info info_store;
  if (ops_info == NULL)
  {
    dds_stream_get_ops_info (desc->ops.ops, &info_store);
    ops_info = &info_store;
  }

  uint32_t descriptor_flags = flagset & DDS_CDR_DESCRIPTOR_PRESERVED_FLAGS;
  descriptor_flags |= ops_info->descriptor_flags & DDS_TOPIC_FIXED_SIZE;

  if (desc->keys.nkeys > 0 || (ops_info->data_types & DDS_DATA_TYPE_CONTAINS_KEY))
  {
    /* Collect all canonical layouts while visiting the sample representation.
       The same struct may appear before its union arm in member-ID order. */
    struct key_props key_properties = {
      .supported_data_representations = ops_info->supported_data_representations,
      .builder = builder };
    (void) dds_stream_key_size (desc->ops.ops, &key_properties, CDR_FIELDS);
    if (key_properties.union_arms)
      ddsrt_ehh_free (key_properties.union_arms);

    if (keysz_xcdrv1 != NULL)
      *keysz_xcdrv1 = key_props_supports_xcdr1 (&key_properties) ? key_properties.sz_xcdrv1 : 0;
    if (keysz_xcdrv2 != NULL)
      *keysz_xcdrv2 = key_properties.sz_xcdrv2;

    if (key_props_supports_xcdr1 (&key_properties) && key_properties.sz_xcdrv1 <= DDS_FIXED_KEY_MAX_SIZE)
      descriptor_flags |= DDS_TOPIC_FIXED_KEY;
    if (key_properties.sz_xcdrv2 <= DDS_FIXED_KEY_MAX_SIZE)
      descriptor_flags |= DDS_TOPIC_FIXED_KEY_XCDR2;

    if (key_properties.is_mutable)
      descriptor_flags |= DDS_TOPIC_KEY_MUTABLE;
    if (key_properties.is_appendable)
      descriptor_flags |= DDS_TOPIC_KEY_APPENDABLE;
    if (key_properties.is_sequence)
      descriptor_flags |= DDS_TOPIC_KEY_SEQUENCE;
    if (key_properties.is_array_nonprim)
      descriptor_flags |= DDS_TOPIC_KEY_ARRAY_NONPRIM;
    if (key_properties.is_union)
      descriptor_flags |= DDS_TOPIC_KEY_UNION;

    const bool may_have_union_headers = key_properties.is_union && (key_properties.is_mutable || key_properties.is_appendable);
    struct key_props hash_key_properties = {
      .mid_table = may_have_union_headers || desc->member_ids.has_keyholder_layouts ? &desc->member_ids : NULL };
    dds_stream_key_size_keyhash (desc, &hash_key_properties);
    if (hash_key_properties.union_arms)
      ddsrt_ehh_free (hash_key_properties.union_arms);
    if (builder)
      builder->table->keyhash_needs_projection = hash_key_properties.stripped_union_header || builder->table->has_keyholder_layouts;

    if (hash_key_properties.sz_xcdrv2 <= DDS_FIXED_KEY_MAX_SIZE)
      descriptor_flags |= DDS_TOPIC_FIXED_KEY_XCDR2_KEYHASH;
  }

  return descriptor_flags;
}

uint32_t dds_stream_descriptor_flags (struct dds_cdrstream_desc *desc, uint32_t flagset, uint32_t *keysz_xcdrv1,
    uint32_t *keysz_xcdrv2)
{
  if (desc->member_ids.op0 == NULL)
  {
    struct dds_cdrstream_desc tmp;
    if (!prepare_standalone_keys (&tmp, desc, &dds_cdrstream_default_allocator))
    {
      if (keysz_xcdrv1)
        *keysz_xcdrv1 = 0;
      if (keysz_xcdrv2)
        *keysz_xcdrv2 = 0;
      return flagset & DDS_CDR_DESCRIPTOR_PRESERVED_FLAGS;
    }
    const uint32_t flags = dds_stream_descriptor_flags_impl (&tmp, flagset, keysz_xcdrv1, keysz_xcdrv2, NULL, NULL);
    fini_standalone_keys (&tmp, &dds_cdrstream_default_allocator);
    return flags;
  }
  return dds_stream_descriptor_flags_impl (desc, flagset, keysz_xcdrv1, keysz_xcdrv2, NULL, NULL);
}

static int key_cmp_idx (const void *va, const void *vb)
{
  const struct dds_cdrstream_desc_key *a = va;
  const struct dds_cdrstream_desc_key *b = vb;
  if (a->idx != b->idx)
    return a->idx < b->idx ? -1 : 1;
  return 0;
}

static void copy_desc_keys (dds_cdrstream_desc_key_t **dst, const struct dds_cdrstream_allocator *allocator, const dds_key_descriptor_t *keys, uint32_t nkeys)
{
  if (nkeys > 0)
  {
    *dst = allocator->malloc (nkeys  * sizeof (**dst));
    for (uint32_t i = 0; i < nkeys; i++)
    {
      (*dst)[i].ops_offs = keys[i].m_offset;
      (*dst)[i].idx = keys[i].m_idx;
    }
  }
  else
  {
    *dst = NULL;
  }
}

static uint32_t mid_hash (const void *va)
{
  const struct dds_cdrstream_desc_mid *m = va;
  return ddsrt_mh3 (&m->adr_offs, sizeof (m->adr_offs), 0);
}

static bool mid_equal (const void *va, const void *vb)
{
  const struct dds_cdrstream_desc_mid *a = va;
  const struct dds_cdrstream_desc_mid *b = vb;
  return a->adr_offs == b->adr_offs;
}

static uint32_t enum_value_set_hash (const void *va)
{
  const struct dds_cdrstream_desc_enum_value_set *s = va;
  return ddsrt_mh3 (&s->setid, sizeof (s->setid), 0);
}

static bool enum_value_set_equal (const void *va, const void *vb)
{
  const struct dds_cdrstream_desc_enum_value_set *a = va;
  const struct dds_cdrstream_desc_enum_value_set *b = vb;
  return a->setid == b->setid;
}

static struct dds_cdrstream_desc_mid *dds_stream_get_op_meta (const struct dds_cdrstream_allocator *allocator, struct dds_cdrstream_desc_mid_table *table, uint32_t op_offs)
{
  if (table->table == NULL)
    table->table = ddsrt_hh_new (1, mid_hash, mid_equal);
  struct dds_cdrstream_desc_mid tmpl = { .adr_offs = op_offs };
  struct dds_cdrstream_desc_mid *m = ddsrt_hh_lookup (table->table, &tmpl);
  if (m == NULL)
  {
    m = allocator->malloc (sizeof (*m));
    memset (m, 0, sizeof (*m));
    m->adr_offs = op_offs;
    m->mid = UINT32_MAX;
    if (!ddsrt_hh_add (table->table, m))
    {
      allocator->free (m);
      m = ddsrt_hh_lookup (table->table, &tmpl);
      assert (m != NULL);
    }
  }
  return m;
}

struct keyholder_members {
  struct keyholder_builder *builder;
  const uint32_t *struct_ops;
  struct dds_cdrstream_desc_mid *meta;
  struct keyholder_member *members;
  uint32_t n, last_id;
  bool reorder;
  bool missing_ids;
  enum keyholder_id_policy id_policy;
};

static void mark_keyholder_checked (struct keyholder_members *fields)
{
  if (fields->meta == NULL)
  {
    struct dds_cdrstream_desc_mid_table *table = fields->builder->table;
    fields->meta = dds_stream_get_op_meta (fields->builder->allocator, table, (uint32_t) (fields->struct_ops - table->op0));
  }
  fields->meta->keyholder_checked = fields->id_policy;
}

/* Flatten inherited members into the derived struct's scope. The first pass
   determines whether wire order is already canonical and visits nested types.
   A second pass fills the layout only when a different program is needed. */
static const uint32_t *collect_keyholder_members (struct keyholder_members *fields, const uint32_t *ops, uint32_t base_offset)
{
  if (DDS_OP (*ops) == DDS_OP_DLC || DDS_OP (*ops) == DDS_OP_PLC)
    ops++;
  while (*ops != DDS_OP_RTS)
  {
    const uint32_t *op = ops;
    uint32_t id = 0;
    if (DDS_OP (*ops) == DDS_OP_PLM)
    {
      const bool is_base = (DDS_PLM_FLAGS (*ops) & DDS_OP_FLAG_BASE) != 0;
      op = ops + DDS_OP_ADR_PLM (*ops);
      id = ops[1];
      ops += 2;
      if (is_base)
      {
        if (!collect_keyholder_members (fields, op, base_offset))
          return NULL;
        continue;
      }
      op = plc_unwrap_union_member (op);
    }
    else if (DDS_OP (*ops) == DDS_OP_JSR)
    {
      if (!collect_keyholder_members (fields, ops + DDS_OP_JUMP (*ops), base_offset))
        return NULL;
      ops++;
      continue;
    }
    else
    {
      assert (DDS_OP (*op) == DDS_OP_ADR);
      ops = dds_stream_skip_adr_insns (*op, op);
      if (op_type_base (*op))
      {
        if ((*op & DDS_OP_FLAG_KEY) &&
            !collect_keyholder_members (fields, op + DDS_OP_ADR_JSR (op[2]), base_offset + op[1]))
          return NULL;
        continue;
      }
      if ((*op & DDS_OP_FLAG_KEY) && !find_member_id (fields->builder->table, op, &id))
      {
        if (fields->id_policy == DDS_CDR_KEYHOLDER_REQUIRE_IDS)
          return NULL;
        fields->missing_ids = true;
      }
    }
    if (*op & DDS_OP_FLAG_KEY)
    {
      if (fields->members)
        fields->members[fields->n] = (struct keyholder_member) { .op = op, .base_offset = base_offset, .id = id };
      else
      {
        fields->reorder |= fields->n > 0 && fields->last_id > id;
        fields->last_id = id;
        const enum dds_stream_typecode type = DDS_OP_TYPE (*op);
        const uint32_t *nested = type == DDS_SOP_VAL_EXT ? op + DDS_OP_ADR_JSR (op[2]) : keyholder_struct_type (type, op);
        if (nested)
        {
          /* Mark the containing struct before descending through a recursive
             sequence. Shared subtypes then only need to be inspected once. */
          mark_keyholder_checked (fields);
          add_keyholder_layout (fields->builder, nested, fields->id_policy);
          if (fields->builder->ret != DDS_RETCODE_OK)
            return NULL;
        }
      }
      fields->n++;
    }
  }
  return ops;
}

static int compare_keyholder_members (const void *va, const void *vb)
{
  const struct keyholder_member *a = va, *b = vb;
  return (a->id > b->id) - (a->id < b->id);
}

static void add_keyholder_layout (struct keyholder_builder *builder, const uint32_t *ops, enum keyholder_id_policy id_policy)
{
  if (builder->ret != DDS_RETCODE_OK || union_value_adr (ops))
    return;
  struct dds_cdrstream_desc_mid_table *table = builder->table;
  struct dds_cdrstream_desc_mid key = { .adr_offs = (uint32_t) (ops - table->op0) };
  struct dds_cdrstream_desc_mid *m = table->table ? ddsrt_hh_lookup (table->table, &key) : NULL;
  if (m && m->keyholder_checked >= id_policy)
    return;

  struct keyholder_members fields = { .builder = builder, .struct_ops = ops, .meta = m, .id_policy = id_policy };
  const uint32_t *end = collect_keyholder_members (&fields, ops, 0);
  if (end == NULL)
  {
    if (builder->ret == DDS_RETCODE_OK)
      builder->ret = DDS_RETCODE_BAD_PARAMETER; /* Missing member IDs for canonical ordering. */
    return;
  }
  const bool has_header = DDS_OP (*ops) == DDS_OP_DLC || DDS_OP (*ops) == DDS_OP_PLC;
  if (fields.missing_ids || (fields.meta && fields.meta->keyholder) || (!has_header && !fields.reorder))
  {
    /* Older collection descriptors omit member IDs. Preserve their writer's
       layout, and decline to reconstruct a peer key when it can differ. */
    if (fields.missing_ids && (has_header || fields.n > 1))
      table->keyhash_order_unknown = true;
    if (fields.meta)
      mark_keyholder_checked (&fields);
    return;
  }
  struct dds_cdrstream_keyholder_layout *layout = builder->allocator->malloc (sizeof (*layout) + fields.n * sizeof (layout->members[0]));
  if (layout == NULL)
  {
    builder->ret = DDS_RETCODE_OUT_OF_RESOURCES;
    return;
  }
  layout->end = end;
  layout->n = fields.n;
  fields.members = layout->members;
  fields.n = 0;
  const uint32_t *end2 = collect_keyholder_members (&fields, ops, 0);
  assert (end == end2 && layout->n == fields.n);
  (void) end2;
  if (fields.reorder)
    qsort (layout->members, layout->n, sizeof (layout->members[0]), compare_keyholder_members);
  mark_keyholder_checked (&fields);
  fields.meta->keyholder = layout;
  table->has_keyholder_layouts = true;
}

static const uint32_t *dds_stream_get_memberid_table (const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, struct dds_cdrstream_desc_mid_table *table)
{
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_OP_MID: {
        struct dds_cdrstream_desc_mid *m = dds_stream_get_op_meta (allocator, table, (uint32_t) (insn & DDS_MID_OFFSET_MASK));
        m->mid = ops[1];
        ops += 2;
        break;
      }
      default:
        abort ();
    }
  }
  return ++ops;
}

static const uint32_t *dds_stream_get_enum_value_sets (const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, struct dds_cdrstream_desc_mid_table *table)
{
  if (table->enum_value_sets == NULL)
    table->enum_value_sets = ddsrt_hh_new (1, enum_value_set_hash, enum_value_set_equal);
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (insn & DDS_OP_MASK)
    {
      case DDS_OP_EVS: {
        const uint32_t setid = (uint32_t) (insn & DDS_MID_OFFSET_MASK);
        const uint32_t default_value = ops[1];
        const uint32_t nvalues = ops[2];
        if (default_value != 0)
          table->has_special_defaults = true;
        struct dds_cdrstream_desc_enum_value_set *s = allocator->malloc (sizeof (*s));
        s->setid = setid;
        s->default_value = default_value;
        s->nvalues = nvalues;
        s->max = 0;
        s->values = nvalues ? allocator->malloc (nvalues * sizeof (*s->values)) : NULL;
        for (uint32_t n = 0; n < nvalues; n++)
        {
          s->values[n] = ops[3 + n];
          assert (n == 0 || s->values[n - 1] < s->values[n]);
        }
        s->max = nvalues ? s->values[nvalues - 1] : 0;
        if (!ddsrt_hh_add (table->enum_value_sets, s))
        {
          if (s->values != NULL)
            allocator->free (s->values);
          allocator->free (s);
        }
        ops += 3 + nvalues;
        break;
      }
      default:
        abort ();
    }
  }
  return ++ops;
}

static const uint32_t *dds_stream_get_enum_value_maps (const struct dds_cdrstream_allocator *allocator, const uint32_t *ops, struct dds_cdrstream_desc_mid_table *table)
{
  if (table->enum_value_sets == NULL)
    abort ();
  uint32_t insn;
  while ((insn = *ops) != DDS_OP_RTS)
  {
    switch (insn & DDS_OP_MASK)
    {
      case DDS_OP_EVM: {
        const uint32_t setid = ops[1];
        struct dds_cdrstream_desc_enum_value_set tmpl = { .setid = setid };
        const struct dds_cdrstream_desc_enum_value_set *s = ddsrt_hh_lookup (table->enum_value_sets, &tmpl);
        assert (s != NULL);
        struct dds_cdrstream_desc_mid *m = dds_stream_get_op_meta (allocator, table, (uint32_t) (insn & DDS_MID_OFFSET_MASK));
        m->enum_value_set = s;
        ops += 2;
        break;
      }
      default:
        abort ();
    }
  }
  return ++ops;
}

static dds_return_t prepare_desc_metadata (struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator,
    uint32_t counted_ops, uint32_t flagset, const struct dds_cdrstream_ops_info *ops_info)
{
  /* Descriptors predating XCDR1 optional support only count sample and key
     operations. Newer descriptors carry their metadata after those words. */
  desc->member_ids = (struct dds_cdrstream_desc_mid_table) { .op0 = desc->ops.ops };
  if (counted_ops < desc->ops.nops)
  {
    const uint32_t *aop = desc->ops.ops + counted_ops;
    while (aop < desc->ops.ops + desc->ops.nops)
    {
      switch (*aop & DDS_OP_MASK)
      {
        case DDS_OP_MID:
          /* Read the member ID table from the ops and store it in a hash table
            (member IDs for non-mutable types, used in XCDR1 member header) */
          aop = dds_stream_get_memberid_table (allocator, aop, &desc->member_ids);
          break;

        case DDS_OP_EVS:
          aop = dds_stream_get_enum_value_sets (allocator, aop, &desc->member_ids);
          break;

        case DDS_OP_EVM:
          aop = dds_stream_get_enum_value_maps (allocator, aop, &desc->member_ids);
          break;

        default:
          abort ();
          break;
      }
    }
  }

  struct keyholder_builder builder = { .table = &desc->member_ids, .allocator = allocator, .ret = DDS_RETCODE_OK };
  desc->flagset = dds_stream_descriptor_flags_impl (desc, flagset, NULL, NULL, ops_info, &builder);
  return builder.ret;
}

dds_return_t dds_cdrstream_desc_init_with_nops (struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator,
    uint32_t size, uint32_t align, uint32_t flagset, const uint32_t *ops, uint32_t nops, const dds_key_descriptor_t *keys, uint32_t nkeys)
{
  desc->size = size;
  desc->align = align;
  desc->opt_size_xcdr1 = 0;
  desc->opt_size_xcdr2 = 0;

  /* Copy keys from topic descriptor, which are ordered by member-id (scoped to their containing
     type. Additionally a copy of the key list in definition order is stored. */
  desc->keys.nkeys = nkeys;
  copy_desc_keys (&desc->keys.keys, allocator, keys, nkeys);
  copy_desc_keys (&desc->keys.keys_definition_order, allocator, keys, nkeys);
  if (desc->keys.nkeys > 0)
    qsort (desc->keys.keys_definition_order, nkeys, sizeof (*desc->keys.keys_definition_order), key_cmp_idx);

  /* Get the actual number of ops, excluding the member ID table ops */
  struct dds_cdrstream_ops_info ops_info;
  uint32_t counted_ops = dds_stream_countops_info (ops, nkeys, keys, &ops_info);
  if (!ops_info.ops_valid || !ops_info.mutable_member_counts_within_limit)
  {
    if (desc->keys.keys != NULL)
      allocator->free (desc->keys.keys);
    if (desc->keys.keys_definition_order != NULL)
      allocator->free (desc->keys.keys_definition_order);
    memset (desc, 0, sizeof (*desc));
    return DDS_RETCODE_BAD_PARAMETER;
  }
  desc->ops.nops = (counted_ops < nops) ? nops : counted_ops;

  /* Copy all ops, including the member ID table (if present) */
  desc->ops.ops = allocator->malloc (desc->ops.nops * sizeof (*desc->ops.ops));
  memcpy (desc->ops.ops, ops, desc->ops.nops * sizeof (*desc->ops.ops));

  dds_return_t ret = prepare_desc_metadata (desc, allocator, counted_ops, flagset, &ops_info);
  if (ret != DDS_RETCODE_OK)
  {
    dds_cdrstream_desc_fini (desc, allocator);
    memset (desc, 0, sizeof (*desc));
  }
  return ret;
}

dds_return_t dds_cdrstream_desc_init (struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator,
    uint32_t size, uint32_t align, uint32_t flagset, const uint32_t *ops, const dds_key_descriptor_t *keys, uint32_t nkeys)
{
  return dds_cdrstream_desc_init_with_nops (desc, allocator, size, align, flagset, ops, 0, keys, nkeys);
}

static void free_member_id (void *vinfo, void *varg)
{
  const struct dds_cdrstream_allocator *allocator = (const struct dds_cdrstream_allocator *) varg;
  struct dds_cdrstream_desc_mid *m = vinfo;
  if (m->keyholder)
    allocator->free (m->keyholder);
  allocator->free (m);
}

static void free_enum_value_set (void *vinfo, void *varg)
{
  const struct dds_cdrstream_allocator *allocator = (const struct dds_cdrstream_allocator *) varg;
  struct dds_cdrstream_desc_enum_value_set *s = vinfo;
  if (s->values != NULL)
    allocator->free (s->values);
  allocator->free (s);
}

static void fini_desc_metadata (struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator)
{
  if (desc->member_ids.table != NULL)
  {
    ddsrt_hh_enum (desc->member_ids.table, free_member_id, (void *) allocator);
    ddsrt_hh_free (desc->member_ids.table);
  }
  if (desc->member_ids.enum_value_sets != NULL)
  {
    ddsrt_hh_enum (desc->member_ids.enum_value_sets, free_enum_value_set, (void *) allocator);
    ddsrt_hh_free (desc->member_ids.enum_value_sets);
  }
}

static void fini_standalone_keys (struct dds_cdrstream_desc *tmp, const struct dds_cdrstream_allocator *allocator)
{
  fini_desc_metadata (tmp, allocator);
  if (tmp->keys.keys_definition_order != tmp->keys.keys)
    allocator->free (tmp->keys.keys_definition_order);
}

static bool prepare_standalone_keys (struct dds_cdrstream_desc *tmp, const struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator)
{
  assert (desc->member_ids.op0 == NULL);
  struct dds_cdrstream_ops_info info;
  dds_stream_get_ops_info (desc->ops.ops, &info);
  if (!info.ops_valid || !info.mutable_member_counts_within_limit)
    return false;

  *tmp = *desc;
  bool reorder = false;
  for (uint32_t i = 0; i < tmp->keys.nkeys; i++)
  {
    const struct dds_cdrstream_desc_key *key = &tmp->keys.keys[i];
    dds_stream_countops_keyoffset (tmp->ops.ops, key->ops_offs, &info.ops_end);
    reorder |= key->idx != i;
  }
  tmp->keys.keys_definition_order = tmp->keys.keys;
  if (reorder)
  {
    const size_t size = tmp->keys.nkeys * sizeof (*tmp->keys.keys);
    if ((tmp->keys.keys_definition_order = allocator->malloc (size)) == NULL)
      return false;
    memcpy (tmp->keys.keys_definition_order, tmp->keys.keys, size);
    qsort (tmp->keys.keys_definition_order, tmp->keys.nkeys, sizeof (*tmp->keys.keys), key_cmp_idx);
  }
  const uint32_t counted_ops = (uint32_t) (info.ops_end - tmp->ops.ops);
  if (prepare_desc_metadata (tmp, allocator, counted_ops, desc->flagset, &info) != DDS_RETCODE_OK)
  {
    fini_standalone_keys (tmp, allocator);
    return false;
  }
  return true;
}

void dds_cdrstream_desc_fini (struct dds_cdrstream_desc *desc, const struct dds_cdrstream_allocator *allocator)
{
  if (desc->keys.nkeys > 0)
  {
    if (desc->keys.keys != NULL)
      allocator->free (desc->keys.keys);
    if (desc->keys.keys_definition_order != NULL)
      allocator->free (desc->keys.keys_definition_order);
  }
  fini_desc_metadata (desc, allocator);
  allocator->free (desc->ops.ops);
}
