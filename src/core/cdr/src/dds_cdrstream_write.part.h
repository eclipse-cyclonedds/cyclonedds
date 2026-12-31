// Copyright(c) 2006 to 2022 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

static const uint32_t *dds_stream_write_implBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind);
static void dds_stream_write_xcdr1_paramheaderBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, bool flag_mu, uint32_t member_id, uint32_t *param_length_offset, bool *alignment_offset_by_4);
static void dds_stream_write_xcdr1_param_list_endBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator);
static void dds_stream_write_xcdr1_paramheader_closeBO (RESTRICT_OSTREAM_T *os, uint32_t param_length_offs, uint32_t len, bool alignment_offset_by_4);

static inline bool dds_stream_write_bool_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const uint8_t val)
{
  dds_os_put1BO (os, allocator, val != 0);
  return true;
}

static bool dds_stream_write_enum_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, uint32_t val, uint32_t max)
{
  const struct dds_cdrstream_desc_enum_value_set *set;
  uint32_t image;
  if (!dds_stream_enum_value_image_from_memory (op, val, &image))
    return write_error_bool ();
  if (!dds_stream_enum_value_set (mid_table, op, max, &set) || !dds_stream_enum_value_valid (set, max, image))
    return write_error_bool ();
  const uint32_t insn = *op;
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1:
      dds_os_put1BO (os, allocator, (uint8_t) image);
      break;
    case 2:
      dds_os_put2BO (os, allocator, (uint16_t) image);
      break;
    case 4:
      dds_os_put4BO (os, allocator, image);
      break;
    default:
      abort ();
  }
  return true;
}

static bool dds_stream_write_bitmask_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, uint32_t insn, const void *addr, uint64_t bits)
{
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1: {
      const uint8_t *ptr = (const uint8_t *) addr;
      if (!bitmask_value_valid (*ptr, bits))
        return write_error_bool ();
      dds_os_put1BO (os, allocator, *ptr);
      break;
    }
    case 2: {
      const uint16_t *ptr = (const uint16_t *) addr;
      if (!bitmask_value_valid (*ptr, bits))
        return write_error_bool ();
      dds_os_put2BO (os, allocator, *ptr);
      break;
    }
    case 4: {
      const uint32_t *ptr = (const uint32_t *) addr;
      if (!bitmask_value_valid (*ptr, bits))
        return write_error_bool ();
      dds_os_put4BO (os, allocator, *ptr);
      break;
    }
    case 8: {
      const uint64_t *ptr = (const uint64_t *) addr;
      if (!bitmask_value_valid (*ptr, bits))
        return write_error_bool ();
      dds_os_put8BO (os, allocator, *ptr);
      break;
    }
    default:
      abort ();
  }
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool dds_stream_write_bstringBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const char *val, uint32_t bound)
{
  assert (bound < UINT32_MAX);
  const size_t len = strnlen (val, bound + 1);
  if (len > bound)
    return false;
  const uint32_t size = (uint32_t) len + 1;
  dds_os_put4BO (os, allocator, size);
  dds_os_put_bytes_base (&os->x, allocator, val, size);
  return true;
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull_all
static bool dds_stream_write_bwstringBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const wchar_t *val, uint32_t bound)
{
  assert (bound < UINT32_MAX);
  const size_t len = wstring_utf16_nlen (val, bound + 1);
  if (len > bound)
    return false;
  const uint32_t n = (uint32_t) len;
  dds_os_put4BO (os, allocator, 2 * n);
  dds_cdr_resize (&os->x, allocator, 2 * n);
  uint16_t * const dst = (uint16_t *) (os->x.m_buffer + os->x.m_index);
  uint32_t di = 0;
  for (uint32_t i = 0; val[i] != L'\0'; i++)
  {
    assert (di < n);
    if ((uint32_t) val[i] < 0x10000)
      dst[di++] = to_BO2u ((uint16_t) val[i]);
    else
    {
      const uint32_t u = (uint32_t) val[i] - 0x10000;
      const uint16_t w1 = (uint16_t) (0xd800 + ((u >> 10) & 0x3ff));
      const uint16_t w2 = (uint16_t) (0xdc00 + (u & 0x3ff));
      dst[di++] = to_BO2u (w1);
      assert (di < n);
      dst[di++] = to_BO2u (w2);
    }
  }
  os->x.m_index += 2 * n;
  return true;
}


ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2))
static bool dds_stream_write_stringBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const char *val)
{
  if (val)
    return dds_stream_write_bstringBO (os, allocator, val, UINT32_MAX - 1);
  else
  {
    dds_os_put4BO (os, allocator, 1);
    dds_os_put1BO (os, allocator, 0);
    return true;
  }
}

ddsrt_attribute_warn_unused_result ddsrt_nonnull ((1, 2))
static bool dds_stream_write_wstringBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const wchar_t *val)
{
  if (val)
    return dds_stream_write_bwstringBO (os, allocator, val, UINT32_MAX - 1);
  else
  {
    dds_os_put4BO (os, allocator, 0);
    return true;
  }
}

ddsrt_attribute_warn_unused_result
static bool dds_stream_write_wcharBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const wchar_t val)
{
  // surrogates are forbidden
  if ((uint32_t) val >= 0xd800 && (uint32_t) val < 0xe000)
    return write_error_bool ();
  else if ((uint32_t) val > 0xffff) // out-of-range
    return write_error_bool ();
  dds_os_put2BO (os, allocator, (uint16_t) val);
  return true;
}

static bool dds_stream_write_bool_arrBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const uint8_t *addr, uint32_t num)
{
  for (uint32_t i = 0; i < num; i++)
  {
    if (!dds_stream_write_bool_valueBO (os, allocator, addr[i]))
      return write_error_bool ();
  }
  return true;
}

static bool dds_stream_write_enum_arrBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *op, const uint32_t *addr, uint32_t num, uint32_t max)
{
  const struct dds_cdrstream_desc_enum_value_set *set;
  if (!dds_stream_enum_value_set (mid_table, op, max, &set))
    return write_error_bool ();
  const uint32_t insn = *op;
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1:
      for (uint32_t i = 0; i < num; i++)
      {
        uint32_t image;
        if (!dds_stream_enum_value_image_from_memory (op, addr[i], &image))
          return write_error_bool ();
        if (!dds_stream_enum_value_valid (set, max, image))
          return write_error_bool ();
        dds_os_put1BO (os, allocator, (uint8_t) image);
      }
      break;
    case 2:
      for (uint32_t i = 0; i < num; i++)
      {
        uint32_t image;
        if (!dds_stream_enum_value_image_from_memory (op, addr[i], &image))
          return write_error_bool ();
        if (!dds_stream_enum_value_valid (set, max, image))
          return write_error_bool ();
        dds_os_put2BO (os, allocator, (uint16_t) image);
      }
      break;
    case 4:
      for (uint32_t i = 0; i < num; i++)
      {
        uint32_t image;
        if (!dds_stream_enum_value_image_from_memory (op, addr[i], &image))
          return write_error_bool ();
        if (!dds_stream_enum_value_valid (set, max, image))
          return write_error_bool ();
        dds_os_put4BO (os, allocator, image);
      }
      break;
    default:
      abort ();
  }
  return true;
}

static bool dds_stream_write_bitmask_arrBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, uint32_t insn, const void *addr, uint32_t num, uint64_t bits)
{
  switch (DDS_OP_TYPE_SZ (insn))
  {
    case 1: {
      const uint8_t *ptr = (const uint8_t *) addr;
      for (uint32_t i = 0; i < num; i++)
      {
        if (!bitmask_value_valid (ptr[i], bits))
          return write_error_bool ();
        dds_os_put1BO (os, allocator, ptr[i]);
      }
      break;
    }
    case 2: {
      const uint16_t *ptr = (const uint16_t *) addr;
      for (uint32_t i = 0; i < num; i++)
      {
        if (!bitmask_value_valid (ptr[i], bits))
          return write_error_bool ();
        dds_os_put2BO (os, allocator, ptr[i]);
      }
      break;
    }
    case 4: {
      const uint32_t *ptr = (const uint32_t *) addr;
      for (uint32_t i = 0; i < num; i++)
      {
        if (!bitmask_value_valid (ptr[i], bits))
          return write_error_bool ();
        dds_os_put4BO (os, allocator, ptr[i]);
      }
      break;
    }
    case 8: {
      const uint64_t *ptr = (const uint64_t *) addr;
      for (uint32_t i = 0; i < num; i++)
      {
        if (!bitmask_value_valid (ptr[i], bits))
          return write_error_bool ();
        dds_os_put8BO (os, allocator, ptr[i]);
      }
      break;
    }
    default:
      abort ();
  }
  return true;
}

static const uint32_t *dds_stream_write_seqBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *addr, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  const dds_sequence_t * const seq = (const dds_sequence_t *) addr;
  uint32_t offs = 0, xcdrv = os->x.m_xcdr_version;

  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t bound_op = seq_is_bounded (DDS_OP_TYPE (insn)) ? 1 : 0;
  uint32_t bound = bound_op ? ops[2] : 0;

  if (is_dheader_needed (subtype, xcdrv))
  {
    /* reserve space for DHEADER */
    dds_os_reserve4BO (os, allocator);
    offs = os->x.m_index;
  }

  const uint32_t num = seq->_length;
  if (bound && num > bound)
    return write_error_ops ();
  if (num > 0 && seq->_buffer == NULL)
    return write_error_ops ();

  dds_os_put4BO (os, allocator, num);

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
        if (!dds_stream_write_bool_arrBO (os, allocator, (const uint8_t *) seq->_buffer, num))
          return NULL;
        ops += 2 + bound_op;
        break;
      case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY: {
        const uint32_t elem_size = get_primitive_size (subtype);
        const align_t cdr_align = dds_cdr_get_align (xcdrv, elem_size);
        void * dst;
        /* Combining put bytes and swap into a single step would improve the performance
           of writing data in non-native endianess. But in most cases the data will
           be written in native endianess, and in that case the swap is a no-op (for writing
           keys a separate function is used). */
        dds_os_put_bytes_aligned_base (&os->x, allocator, seq->_buffer, num, elem_size, cdr_align, &dst);
        dds_stream_to_BO_insitu (dst, elem_size, num);
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_ENU:
        if (!dds_stream_write_enum_arrBO (os, allocator, mid_table, ops, (const uint32_t *) seq->_buffer, num, ops[2 + bound_op]))
          return NULL;
        ops += 3 + bound_op;
        break;
      case DDS_SOP_VAL_BMK: {
        if (!dds_stream_write_bitmask_arrBO (os, allocator, insn, seq->_buffer, num, bitmask_bits_hl (ops[2 + bound_op], ops[3 + bound_op])))
          return NULL;
        ops += 4 + bound_op;
        break;
      }
      case DDS_SOP_VAL_STR: {
        const char **ptr = (const char **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_stringBO (os, allocator, ptr[i]))
            return NULL;
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_WSTR: {
        const wchar_t **ptr = (const wchar_t **) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_wstringBO (os, allocator, ptr[i]))
            return NULL;
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_BST: {
        const char *ptr = (const char *) seq->_buffer;
        const uint32_t elem_size = ops[2 + bound_op];
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_bstringBO (os, allocator, ptr + i * elem_size, elem_size - 1))
            return NULL;
        ops += 3 + bound_op;
        break;
      }
      case DDS_SOP_VAL_BWSTR: {
        const wchar_t *ptr = (const wchar_t *) seq->_buffer;
        const uint32_t elem_size = ops[2 + bound_op];
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_bwstringBO (os, allocator, ptr + i * elem_size, elem_size - 1))
            return NULL;
        ops += 3 + bound_op;
        break;
      }
      case DDS_SOP_VAL_WCHAR: {
        const wchar_t *ptr = (const wchar_t *) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_wcharBO (os, allocator, ptr[i]))
            return NULL;
        ops += 2 + bound_op;
        break;
      }
      case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
        const uint32_t elem_size = ops[2 + bound_op];
        const uint32_t jmp = DDS_OP_ADR_JMP (ops[3 + bound_op]);
        uint32_t const * const jsr_ops = ops + DDS_OP_ADR_JSR (ops[3 + bound_op]);
        ops += (jmp ? jmp : (4 + bound_op)); /* FIXME: why would jmp be 0? */
        if (*jsr_ops == DDS_OP_RTS)
          break;
        const char *ptr = (const char *) seq->_buffer;
        for (uint32_t i = 0; i < num; i++)
          if (!dds_stream_write_implBO (os, allocator, mid_table, ptr + i * elem_size, jsr_ops, key_scope_for_type (subtype), cdr_kind))
            return NULL;
        break;
      }
      case DDS_SOP_VAL_EXT:
        abort (); /* op type EXT as sequence subtype not supported */
        return NULL;
    }
  }

  /* write DHEADER */
  if (is_dheader_needed (subtype, xcdrv))
    *((uint32_t *) (os->x.m_buffer + offs - 4)) = to_BO4u(os->x.m_index - offs);

  return ops;
}

static const uint32_t *dds_stream_write_arrBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *addr, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  const enum dds_stream_typecode subtype = DDS_OP_SUBTYPE (insn);
  uint32_t offs = 0, xcdrv = os->x.m_xcdr_version;
  if (is_dheader_needed (subtype, xcdrv))
  {
    /* reserve space for DHEADER */
    dds_os_reserve4BO (os, allocator);
    offs = os->x.m_index;
  }
  const uint32_t num = ops[2];
  switch (subtype)
  {
    case DDS_SOP_VAL_BLN:
      if (!dds_stream_write_bool_arrBO (os, allocator, (const uint8_t *) addr, num))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_1BY: case DDS_SOP_VAL_2BY: case DDS_SOP_VAL_4BY: case DDS_SOP_VAL_8BY: case DDS_SOP_VAL_16BY: {
      const uint32_t elem_size = get_primitive_size (subtype);
      const align_t cdr_align = dds_cdr_get_align (xcdrv, elem_size);
      void * dst;
      /* See comment for stream_write_seq, swap is a no-op in most cases */
      dds_os_put_bytes_aligned_base (&os->x, allocator, addr, num, elem_size, cdr_align, &dst);
      dds_stream_to_BO_insitu (dst, elem_size, num);
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_ENU:
      if (!dds_stream_write_enum_arrBO (os, allocator, mid_table, ops, (const uint32_t *) addr, num, ops[3]))
        return NULL;
      ops += 4;
      break;
    case DDS_SOP_VAL_BMK:
      if (!dds_stream_write_bitmask_arrBO (os, allocator, insn, addr, num, bitmask_bits_hl (ops[3], ops[4])))
        return NULL;
      ops += 5;
      break;
    case DDS_SOP_VAL_STR: {
      const char **ptr = (const char **) addr;
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_stringBO (os, allocator, ptr[i]))
          return NULL;
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_WSTR: {
      const wchar_t **ptr = (const wchar_t **) addr;
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_wstringBO (os, allocator, ptr[i]))
          return NULL;
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_BST: {
      const char *ptr = (const char *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_bstringBO (os, allocator, ptr + i * elem_size, elem_size - 1))
          return NULL;
      ops += 5;
      break;
    }
    case DDS_SOP_VAL_BWSTR: {
      const wchar_t *ptr = (const wchar_t *) addr;
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_bwstringBO (os, allocator, ptr + i * elem_size, elem_size - 1))
          return NULL;
      ops += 5;
      break;
    }
    case DDS_SOP_VAL_WCHAR: {
      const wchar_t *ptr = (const wchar_t *) addr;
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_wcharBO (os, allocator, ptr[i]))
          return NULL;
      ops += 3;
      break;
    }
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: {
      const uint32_t * jsr_ops = ops + DDS_OP_ADR_JSR (ops[3]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[3]);
      const uint32_t elem_size = ops[4];
      for (uint32_t i = 0; i < num; i++)
        if (!dds_stream_write_implBO (os, allocator, mid_table, addr + i * elem_size, jsr_ops, key_scope_for_type (subtype), cdr_kind))
          return NULL;
      ops += (jmp ? jmp : 5);
      break;
    }
    case DDS_SOP_VAL_EXT:
      abort (); /* op type EXT as array subtype not supported */
      break;
  }

  /* write DHEADER */
  if (is_dheader_needed (subtype, xcdrv))
    *((uint32_t *) (os->x.m_buffer + offs - 4)) = to_BO4u(os->x.m_index - offs);

  return ops;
}

ddsrt_nonnull_all ddsrt_attribute_warn_unused_result
static bool dds_stream_write_union_discriminantBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const uint32_t *ops, uint32_t insn, const void *addr, uint64_t *disc)
{
  enum dds_stream_typecode type = DDS_OP_SUBTYPE (insn);
  assert (is_primitive_or_enum_or_bitmask_type (type));
  switch (type)
  {
    case DDS_SOP_VAL_BLN:
      *disc = *((const uint8_t *) addr) != 0;
      if (!dds_stream_write_bool_valueBO (os, allocator, (uint8_t) *disc))
        return false;
      break;
    case DDS_SOP_VAL_1BY:
      *disc = *((const uint8_t *) addr);
      dds_os_put1BO (os, allocator, (uint8_t) *disc);
      break;
    case DDS_SOP_VAL_2BY:
      *disc = *((const uint16_t *) addr);
      dds_os_put2BO (os, allocator, (uint16_t) *disc);
      break;
    case DDS_SOP_VAL_WCHAR:
      *disc = (uint64_t) *((const wchar_t *) addr);
      if (!dds_stream_write_wcharBO (os, allocator, *((const wchar_t *) addr)))
        return false;
      break;
    case DDS_SOP_VAL_4BY:
      *disc = *((const uint32_t *) addr);
      dds_os_put4BO (os, allocator, (uint32_t) *disc);
      break;
    case DDS_SOP_VAL_8BY:
      *disc = *((const uint64_t *) addr);
      dds_os_put8BO (os, allocator, *disc);
      break;
    case DDS_SOP_VAL_ENU: {
      const uint32_t val = *((const uint32_t *) addr);
      uint32_t image;
      if (!dds_stream_enum_value_image_from_memory (ops, val, &image))
        return false;
      *disc = image;
      if (!dds_stream_write_enum_valueBO (os, allocator, mid_table, ops, val, ops[4]))
        return false;
      break;
    }
    case DDS_SOP_VAL_BMK: {
      switch (DDS_OP_TYPE_SZ (insn))
      {
        case 1: *disc = *((const uint8_t *) addr); break;
        case 2: *disc = *((const uint16_t *) addr); break;
        case 4: *disc = *((const uint32_t *) addr); break;
        default: /* case 8: */ *disc = *((const uint64_t *) addr); break;
      }
      if (!dds_stream_write_bitmask_valueBO (os, allocator, insn, addr, bitmask_bits_hl (ops[4], ops[5])))
        return false;
      break;
    }
    default:
      abort ();
  }
  return true;
}

static bool dds_stream_write_union_case_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *baseaddr, const uint32_t *jeq_op, enum cdr_data_kind cdr_kind)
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
    if (valaddr == NULL)
      return false;
  }

  switch (valtype)
  {
    case DDS_SOP_VAL_BLN:
      if (!dds_stream_write_bool_valueBO (os, allocator, *(const uint8_t *) valaddr))
        return false;
      break;
    case DDS_SOP_VAL_1BY: dds_os_put1BO (os, allocator, *(const uint8_t *) valaddr); break;
    case DDS_SOP_VAL_2BY: dds_os_put2BO (os, allocator, *(const uint16_t *) valaddr); break;
    case DDS_SOP_VAL_4BY: dds_os_put4BO (os, allocator, *(const uint32_t *) valaddr); break;
    case DDS_SOP_VAL_8BY: dds_os_put8BO (os, allocator, *(const uint64_t *) valaddr); break;
    case DDS_SOP_VAL_16BY: dds_os_put16BO (os, allocator, *(const ddsrt_uint128_t *) valaddr); break;
    case DDS_SOP_VAL_ENU:
      if (!dds_stream_write_enum_valueBO (os, allocator, mid_table, jeq_op, *((const uint32_t *) valaddr), jeq_op[3]))
        return false;
      break;
    case DDS_SOP_VAL_STR:
      if (!dds_stream_write_stringBO (os, allocator, *(const char **) valaddr))
        return false;
      break;
    case DDS_SOP_VAL_WSTR:
      if (!dds_stream_write_wstringBO (os, allocator, *(const wchar_t **) valaddr))
        return false;
      break;
    case DDS_SOP_VAL_WCHAR:
      if (!dds_stream_write_wcharBO (os, allocator, *((const wchar_t *) valaddr)))
        return false;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: case DDS_SOP_VAL_ARR: case DDS_SOP_VAL_UNI: case DDS_SOP_VAL_STU: case DDS_SOP_VAL_BMK:
    case DDS_SOP_VAL_BST: case DDS_SOP_VAL_BWSTR:
      if (!dds_stream_write_implBO (os, allocator, mid_table, valaddr, jeq_op + DDS_OP_ADR_JSR (jeq_op[0]), key_scope_for_type (valtype), cdr_kind))
        return false;
      break;
    case DDS_SOP_VAL_EXT:
      abort (); /* op type EXT as union subtype not supported */
      break;
  }
  return true;
}

static bool dds_stream_write_xcdr2_mutable_union_memberBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, uint32_t member_id, bool must_understand, bool (*write_value) (RESTRICT_OSTREAM_T *, const struct dds_cdrstream_allocator *, void *), void *arg)
{
  uint32_t data_offs = dds_os_reserve8BO (os, allocator);
  if (!write_value (os, allocator, arg))
    return false;
  uint32_t em_hdr = LENGTH_CODE_NEXTINT << 28;
  if (must_understand)
    em_hdr |= EMHEADER_FLAG_MUSTUNDERSTAND;
  em_hdr |= member_id & EMHEADER_MEMBERID_MASK;
  uint32_t *em_hdr_ptr = (uint32_t *) (os->x.m_buffer + data_offs - 8);
  em_hdr_ptr[0] = to_BO4u (em_hdr);
  em_hdr_ptr[1] = to_BO4u (os->x.m_index - data_offs);
  return true;
}

static bool dds_stream_write_mutable_union_disc_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, void *varg)
{
  struct write_mutable_union_disc_arg *arg = varg;
  return dds_stream_write_union_discriminantBO (os, allocator, arg->mid_table, arg->ops, arg->insn, arg->discaddr, arg->disc);
}

static bool dds_stream_write_mutable_union_case_valueBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, void *varg)
{
  struct write_mutable_union_case_arg *arg = varg;
  return dds_stream_write_union_case_valueBO (os, allocator, arg->mid_table, arg->baseaddr, arg->jeq_op, arg->cdr_kind);
}

static const uint32_t *dds_stream_write_mutable_uniBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *discaddr, const char *baseaddr, const uint32_t *ops, uint32_t insn, enum cdr_data_kind cdr_kind)
{
  uint64_t disc;
  uint32_t dheader_offs = 0, data_offs = 0;
  if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
  {
    dheader_offs = dds_os_reserve4BO (os, allocator);
    data_offs = os->x.m_index;
  }

  if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
  {
    struct write_mutable_union_disc_arg arg = { mid_table, ops, insn, discaddr, &disc };
    if (!dds_stream_write_xcdr2_mutable_union_memberBO (os, allocator, 0, true, dds_stream_write_mutable_union_disc_valueBO, &arg))
      return NULL;
  }
  else
  {
    uint32_t param_length_offs;
    bool alignment_offset_by_4;
    dds_stream_write_xcdr1_paramheaderBO (os, allocator, true, 0, &param_length_offs, &alignment_offset_by_4);
    if (!dds_stream_write_union_discriminantBO (os, allocator, mid_table, ops, insn, discaddr, &disc))
      return NULL;
    dds_stream_write_xcdr1_paramheader_closeBO (os, param_length_offs, os->x.m_index - param_length_offs, alignment_offset_by_4);
  }

  if (union_has_serialized_case (insn, cdr_kind))
  {
    uint32_t const * const jeq_op = find_union_case (ops, disc);
    if (jeq_op)
    {
      uint32_t member_id;
      if (!find_member_id (mid_table, jeq_op, &member_id))
        return write_error_ops ();
      if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
      {
        struct write_mutable_union_case_arg arg = { mid_table, baseaddr, jeq_op, cdr_kind };
        if (!dds_stream_write_xcdr2_mutable_union_memberBO (os, allocator, member_id, false, dds_stream_write_mutable_union_case_valueBO, &arg))
          return NULL;
      }
      else
      {
        uint32_t param_length_offs;
        bool alignment_offset_by_4;
        dds_stream_write_xcdr1_paramheaderBO (os, allocator, false, member_id, &param_length_offs, &alignment_offset_by_4);
        if (!dds_stream_write_union_case_valueBO (os, allocator, mid_table, baseaddr, jeq_op, cdr_kind))
          return NULL;
        dds_stream_write_xcdr1_paramheader_closeBO (os, param_length_offs, os->x.m_index - param_length_offs, alignment_offset_by_4);
      }
    }
  }
  if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    *((uint32_t *) (os->x.m_buffer + dheader_offs - 4)) = to_BO4u (os->x.m_index - data_offs);
  else
    dds_stream_write_xcdr1_param_list_endBO (os, allocator);
  return ops + DDS_OP_ADR_JMP (ops[3]);
}

static const uint32_t *dds_stream_write_uniBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *discaddr, const char *baseaddr, const uint32_t *ops, uint32_t insn, bool mutable_union, enum cdr_data_kind cdr_kind)
{
  if (mutable_union)
    return dds_stream_write_mutable_uniBO (os, allocator, mid_table, discaddr, baseaddr, ops, insn, cdr_kind);

  uint64_t disc;
  if (!dds_stream_write_union_discriminantBO (os, allocator, mid_table, ops, insn, discaddr, &disc))
    return NULL;
  if (!union_has_serialized_case (insn, cdr_kind))
    return ops + DDS_OP_ADR_JMP (ops[3]);
  uint32_t const * const jeq_op = find_union_case (ops, disc);
  ops += DDS_OP_ADR_JMP (ops[3]);
  if (jeq_op && !dds_stream_write_union_case_valueBO (os, allocator, mid_table, baseaddr, jeq_op, cdr_kind))
    return write_error_ops ();
  return ops;
}

static void dds_stream_write_xcdr1_paramheaderBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, bool flag_mu, uint32_t member_id, uint32_t *param_length_offset, bool *alignment_offset_by_4)
{
  // Always using long PL encoding
  uint16_t phdr = DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_EXTENDED; // support for FLAG_IMPL_EXT not implemented
  uint16_t slen = DDS_XCDR1_PL_SHORT_PID_EXT_LEN;
  uint32_t pid = (flag_mu ? DDS_XCDR1_PL_LONG_FLAG_MU : 0) | (member_id & DDS_XCDR1_PL_LONG_MID_MASK);

  dds_cdr_alignto_clear_and_resize_base (&os->x, allocator, dds_cdr_get_align (os->x.m_xcdr_version, 4), 4);
  dds_os_put2BO (os, allocator, phdr);
  dds_os_put2BO (os, allocator, slen);
  dds_os_put4BO (os, allocator, pid);
  *param_length_offset = dds_os_reserve4BO (os, allocator);
  // Ghastly XCDR1 alignment rules for mutable encoding and the encoding of optionals in non-mutable structs
  // require us to pretend that the value starts at an offset 0 mod 8. The caller is expected to undo the
  // change to os->x.m_align_off
  if (((os->x.m_index - os->x.m_align_off) % 8) == 0)
    *alignment_offset_by_4 = false;
  else
  {
    assert ((os->x.m_index % 4) == 0);
    assert (os->x.m_index >= 4);
    os->x.m_align_off += 4;
    *alignment_offset_by_4 = true;
  }
}

static void dds_stream_write_xcdr1_param_list_endBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator)
{
  // XTypes 1.3 table 34: must understand should be set in generated CDR
  uint16_t phdr = DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_LIST_END;
  uint16_t slen = 0;

  dds_cdr_alignto_clear_and_resize_base (&os->x, allocator, dds_cdr_get_align (os->x.m_xcdr_version, 4), 4);
  dds_os_put2BO (os, allocator, phdr);
  dds_os_put2BO (os, allocator, slen);
}

static void dds_stream_write_xcdr1_paramheader_closeBO (RESTRICT_OSTREAM_T *os, uint32_t param_length_offs, uint32_t len, bool alignment_offset_by_4)
{
  *((uint32_t *) (os->x.m_buffer + param_length_offs - 4)) = to_BO4u (len);
  if (alignment_offset_by_4)
  {
    assert (os->x.m_align_off >= 4);
    os->x.m_align_off -= 4;
  }
}

static const uint32_t *dds_stream_write_adrBO (uint32_t insn, RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
{
  // When writing key CDR, don't require an external member to be malloc'ed
  // and initialized (see also comment in dds_stream_read_adr)
  if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (insn, scope))
    return dds_stream_skip_adr_insns (insn, ops);

  const void *addr = data + ops[1];
  if (op_type_external (insn) || op_type_optional (insn) || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR)
  {
    addr = *(char **) addr;
    if (addr == NULL && !(op_type_optional (insn) || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR))
      return write_error_ops ();
  }

  uint32_t param_length_offs = 0;
  bool alignment_offset_by_4 = false; // for XCDR1 alignment rules
  if (op_type_optional (insn) && scope != CDR_PL_MEMBER)
  {
    bool present = (addr != NULL);
    if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1)
    {
      uint32_t flags = DDS_OP_FLAGS (insn);
      // RTI can't handle "must understand" on key fields where it doesn't expect it, hence only
      // setting must_understand if FLAG_MU, rather than if (FLAG_MU | FLAG_KEY)
      bool must_understand = flags & DDS_OP_FLAG_MU;
      uint32_t member_id;
      if (!find_member_id (mid_table, ops, &member_id))
        return write_error_ops ();
      dds_stream_write_xcdr1_paramheaderBO (os, allocator, must_understand, member_id, &param_length_offs, &alignment_offset_by_4);
      if (!present)
        dds_stream_write_xcdr1_paramheader_closeBO (os, param_length_offs, 0, alignment_offset_by_4);
    }
    else // DDSI_RTPS_CDR_ENC_VERSION_2
    {
      dds_os_put1BO (os, allocator, present ? 1 : 0);
    }
    if (!present)
      return dds_stream_skip_adr_insns (insn, ops);
  }
  assert (addr || DDS_OP_TYPE (insn) == DDS_SOP_VAL_STR || DDS_OP_TYPE (insn) == DDS_SOP_VAL_WSTR);

  switch (DDS_OP_TYPE (insn))
  {
    case DDS_SOP_VAL_BLN:
      if (!dds_stream_write_bool_valueBO (os, allocator, *((const uint8_t *) addr)))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_1BY: dds_os_put1BO (os, allocator, *((const uint8_t *) addr)); ops += 2; break;
    case DDS_SOP_VAL_2BY: dds_os_put2BO (os, allocator, *((const uint16_t *) addr)); ops += 2; break;
    case DDS_SOP_VAL_4BY: dds_os_put4BO (os, allocator, *((const uint32_t *) addr)); ops += 2; break;
    case DDS_SOP_VAL_8BY: dds_os_put8BO (os, allocator, *((const uint64_t *) addr)); ops += 2; break;
    case DDS_SOP_VAL_16BY: dds_os_put16BO (os, allocator, *((const ddsrt_uint128_t *) addr)); ops += 2; break;
    case DDS_SOP_VAL_ENU:
      if (!dds_stream_write_enum_valueBO (os, allocator, mid_table, ops, *((const uint32_t *) addr), ops[2]))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_BMK:
      if (!dds_stream_write_bitmask_valueBO (os, allocator, insn, addr, bitmask_bits_hl (ops[2], ops[3])))
        return NULL;
      ops += 4;
      break;
    case DDS_SOP_VAL_STR:
      if (!dds_stream_write_stringBO (os, allocator, (const char *) addr))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_WSTR:
      if (!dds_stream_write_wstringBO (os, allocator, (const wchar_t *) addr))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_BST:
      if (!dds_stream_write_bstringBO (os, allocator, (const char *) addr, ops[2] - 1))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_BWSTR:
      if (!dds_stream_write_bwstringBO (os, allocator, (const wchar_t *) addr, ops[2] - 1))
        return NULL;
      ops += 3;
      break;
    case DDS_SOP_VAL_WCHAR:
      if (!dds_stream_write_wcharBO (os, allocator, *((const wchar_t *) addr)))
        return NULL;
      ops += 2;
      break;
    case DDS_SOP_VAL_SEQ: case DDS_SOP_VAL_BSQ: ops = dds_stream_write_seqBO (os, allocator, mid_table, addr, ops, insn, cdr_kind); break;
    case DDS_SOP_VAL_ARR: ops = dds_stream_write_arrBO (os, allocator, mid_table, addr, ops, insn, cdr_kind); break;
    case DDS_SOP_VAL_UNI: ops = dds_stream_write_uniBO (os, allocator, mid_table, addr, data, ops, insn, false, cdr_kind); break;
    case DDS_SOP_VAL_EXT: {
      const uint32_t *jsr_ops = ops + DDS_OP_ADR_JSR (ops[2]);
      const uint32_t jmp = DDS_OP_ADR_JMP (ops[2]);

      /* skip DLC instruction for base type, so that the DHEADER is not
          serialized for base types */
      if (op_type_base (insn) && op_is_dlc (jsr_ops[0]))
        jsr_ops++;

      /* The referenced value has its own extensibility and key projection. */
      if (!dds_stream_write_implBO (os, allocator, mid_table, addr, jsr_ops, key_scope_for_value (cdr_kind, jsr_ops), cdr_kind))
        return NULL;
      ops += jmp ? jmp : 3;
      break;
    }
    case DDS_SOP_VAL_STU: abort (); break; /* op type STU only supported as subtype */
  }

  // In case XCDR1, optional member of a non-mutable type: set the parameter length in the (extended) parameter header
  if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_1 && op_type_optional (insn) && scope != CDR_PL_MEMBER)
    dds_stream_write_xcdr1_paramheader_closeBO (os, param_length_offs, os->x.m_index - param_length_offs, alignment_offset_by_4);
  return ops;
}

static const uint32_t *dds_stream_write_delimitedBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  uint32_t offs = dds_os_reserve4BO (os, allocator);
  if (!(ops = dds_stream_write_implBO (os, allocator, mid_table, data, ops + 1, scope, cdr_kind)))
    return NULL;

  /* add dheader, which is the serialized size of the data */
  *((uint32_t *) (os->x.m_buffer + offs - 4)) = to_BO4u (os->x.m_index - offs);
  return ops;
}

static bool dds_stream_write_xcdr1_pl_memberBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, uint32_t mid, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  const uint32_t *member_ops = plc_unwrap_union_member (ops);

  /* get flags from first member op */
  uint32_t flags = DDS_OP_FLAGS (member_ops[0]);
  bool is_key = flags & DDS_OP_FLAG_KEY;
  // RTI can't handle the "must understand" flag on keys that do not have it set explicit in XCDR1
  // mode, so we have to leave it unset despite it being required and actually serving a purpose
  // when type discovery isn't available
  bool must_understand = flags & DDS_OP_FLAG_MU;

  if (cdr_kind != CDR_KIND_DATA && !is_key)
    return true;

  uint32_t param_length_offs = 0;
  bool alignment_offset_by_4 = false; // for XCDR1 alignment rules
  dds_stream_write_xcdr1_paramheaderBO (os, allocator, must_understand, mid, &param_length_offs, &alignment_offset_by_4);

  if (!(dds_stream_write_implBO (os, allocator, mid_table, data, ops, CDR_PL_MEMBER, cdr_kind)))
    return false;

  // XTypes 1.3 says the parameter length in the header must be the exact length
  // of the serialized data. However, Xtypes 1.1 said it should be a multiple of 4.
  // RTI unfortunately sticks to XTypes 1.1 until very recently and doesn't handle
  // well-formed XCDR1 (and neither does Wireshark).
  dds_cdr_alignto_clear_and_resize_base (&os->x, allocator, dds_cdr_get_align (os->x.m_xcdr_version, 4), 0);
  dds_stream_write_xcdr1_paramheader_closeBO (os, param_length_offs, os->x.m_index - param_length_offs, alignment_offset_by_4);

  return true;
}

static bool dds_stream_write_xcdr2_pl_memberBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, uint32_t mid, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  const uint32_t *member_ops = plc_unwrap_union_member (ops);

  assert (!(mid & ~EMHEADER_MEMBERID_MASK));

  /* get flags from first member op */
  uint32_t flags = DDS_OP_FLAGS (member_ops[0]);
  bool is_key = flags & DDS_OP_FLAG_KEY;
  // RTI can't handle "must understand" on key fields where it doesn't expect it, hence only
  // setting must_understand if FLAG_MU, rather than if (FLAG_MU | FLAG_KEY)
  bool must_understand = flags & DDS_OP_FLAG_MU;

  if (cdr_kind != CDR_KIND_DATA && !is_key)
    return true;

  uint32_t lc = get_length_code (ops);
  assert (lc <= LENGTH_CODE_ALSO_NEXTINT8);
  uint32_t data_offs = (lc != LENGTH_CODE_NEXTINT) ? dds_os_reserve4BO (os, allocator) : dds_os_reserve8BO (os, allocator);
  if (!(dds_stream_write_implBO (os, allocator, mid_table, data, ops, CDR_PL_MEMBER, cdr_kind)))
    return false;

  /* add emheader with data length code and flags and optionally the serialized size of the data */
  uint32_t em_hdr = 0;
  if (must_understand)
    em_hdr |= EMHEADER_FLAG_MUSTUNDERSTAND;
  em_hdr |= lc << 28;
  em_hdr |= mid & EMHEADER_MEMBERID_MASK;

  uint32_t *em_hdr_ptr = (uint32_t *) (os->x.m_buffer + data_offs - (lc == LENGTH_CODE_NEXTINT ? 8 : 4));
  em_hdr_ptr[0] = to_BO4u (em_hdr);
  if (lc == LENGTH_CODE_NEXTINT)
    em_hdr_ptr[1] = to_BO4u (os->x.m_index - data_offs);  /* member size in next_int field in emheader */
  return true;
}

static const uint32_t *dds_stream_write_pl_memberlistBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind)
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
          if (!dds_stream_write_pl_memberlistBO (os, allocator, mid_table, data, plm_ops, cdr_kind))
            return NULL;
        }
        else if (is_member_present (data, plm_ops))
        {
          uint32_t member_id = ops[1];
          if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          {
            if (!dds_stream_write_xcdr2_pl_memberBO (os, allocator, member_id, mid_table, data, plm_ops, cdr_kind))
              return NULL;
          }
          else
          {
            if (!dds_stream_write_xcdr1_pl_memberBO (os, allocator, member_id, mid_table, data, plm_ops, cdr_kind))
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

static const uint32_t *dds_stream_write_xcdr1_plBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  /* write members, including members from base types */
  ops = dds_stream_write_pl_memberlistBO (os, allocator, mid_table, data, ops, cdr_kind);

  /* write the list-end parameter */
  dds_stream_write_xcdr1_param_list_endBO (os, allocator);

  return ops;
}

static const uint32_t *dds_stream_write_xcdr2_plBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind)
{
  /* alloc space for dheader */
  dds_os_reserve4BO (os, allocator);
  uint32_t data_offs = os->x.m_index;

  /* write members, including members from base types */
  ops = dds_stream_write_pl_memberlistBO (os, allocator, mid_table, data, ops, cdr_kind);

  /* write serialized size in dheader */
  *((uint32_t *) (os->x.m_buffer + data_offs - 4)) = to_BO4u (os->x.m_index - data_offs);
  return ops;
}

static const uint32_t *dds_stream_write_plcBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops, enum cdr_data_kind cdr_kind, enum cdr_member_scope scope)
{
  if (op_is_union_adr (*ops))
  {
    if (cdr_kind != CDR_KIND_DATA && !member_is_selected_key (*ops, scope))
      return dds_stream_skip_adr_insns (*ops, ops);
    return dds_stream_write_uniBO (os, allocator, mid_table, data + ops[1], data, ops, *ops, true, cdr_kind);
  }
  else if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
    return dds_stream_write_xcdr2_plBO (os, allocator, mid_table, data, ops, cdr_kind);
  else
    return dds_stream_write_xcdr1_plBO (os, allocator, mid_table, data, ops, cdr_kind);
}

static const uint32_t *dds_stream_write_implBO (RESTRICT_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops0, enum cdr_member_scope scope, enum cdr_data_kind cdr_kind)
{
  const uint32_t *ops = ops0; // clang warns about testing a non-null pointer otherwise
  if (cdr_kind == CDR_KIND_KEYHASH)
  {
    ops = keyhash_union_body (ops);
    const struct dds_cdrstream_keyholder_layout *layout = keyholder_layout (mid_table, ops);
    if (layout != NULL)
    {
      for (uint32_t i = 0; i < layout->n; i++)
      {
        const struct keyholder_member *m = &layout->members[i];
        if (!dds_stream_write_adrBO (*m->op, os, allocator, mid_table, data + m->base_offset, m->op, CDR_FIELDS, cdr_kind))
          return NULL;
      }
      return layout->end;
    }
  }
  uint32_t insn;
  while (ops && (insn = *ops) != DDS_OP_RTS)
  {
    switch (DDS_OP (insn))
    {
      case DDS_SOP_ADR:
        ops = dds_stream_write_adrBO (insn, os, allocator, mid_table, data, ops, scope, cdr_kind);
        break;
      case DDS_SOP_JSR:
        if (!dds_stream_write_implBO (os, allocator, mid_table, data, ops + DDS_OP_JUMP (insn), scope, cdr_kind))
          return NULL;
        ops++;
        break;
      case DDS_SOP_RTS: case DDS_SOP_JEQ: case DDS_SOP_JEQ4: case DDS_SOP_KOF: case DDS_SOP_PLM: case DDS_SOP_MID:
        abort ();
        break;
      case DDS_SOP_DLC:
        if (os->x.m_xcdr_version == DDSI_RTPS_CDR_ENC_VERSION_2)
          ops = dds_stream_write_delimitedBO (os, allocator, mid_table, data, ops, cdr_kind, delimited_scope (scope));
        else
          ops = dds_stream_write_implBO (os, allocator, mid_table, data, ops + 1, delimited_scope (scope), cdr_kind);
        break;
      case DDS_SOP_PLC:
        ops = dds_stream_write_plcBO (os, allocator, mid_table, data, ops + 1, cdr_kind, scope);
        break;
    }
  }
  return ops;
}

const uint32_t *dds_stream_write_with_midBO (DDS_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const struct dds_cdrstream_desc_mid_table *mid_table, const char *data, const uint32_t *ops)
{
  const struct dds_cdrstream_desc_mid_table empty_mid_table = { .table = (struct ddsrt_hh *) &ddsrt_hh_empty, .op0 = ops };
  RESTRICT_OSTREAM_T ros;
  memcpy (&ros, os, sizeof (*os));
  ros.x.m_align_off = 0;
  const uint32_t *ret = dds_stream_write_implBO (&ros, allocator, mid_table ? mid_table : &empty_mid_table, data, ops, CDR_FIELDS, CDR_KIND_DATA);
  memcpy (os, &ros, sizeof (*os));
  return ret;
}

const uint32_t *dds_stream_writeBO (DDS_OSTREAM_T *os, const struct dds_cdrstream_allocator *allocator, const char *data, const uint32_t *ops)
{
  return dds_stream_write_with_midBO (os, allocator, NULL, data, ops);
}
