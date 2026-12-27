// Copyright(c) 2021 to 2022 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include <wchar.h>
#include <stdint.h>
#include <setjmp.h>

#include "CUnit/Theory.h"
#include "dds/dds.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsrt/bswap.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/hopscotch.h"
#include "dds/ddsrt/io.h"
#include "dds/ddsrt/random.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsrt/countargs.h"
#include "dds/ddsrt/foreach.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds/ddsc/dds_public_impl.h"
#include "dds/ddsc/dds_internal_api.h"
#include "dds/cdr/dds_cdrstream.h"
#include "dds__serdata_default.h"
#include "dds__topic.h"
#include "test_util.h"
#include "MinXcdrVersion.h"
#include "CdrStreamOptimize.h"
#include "CdrStreamSkipDefault.h"
#include "CdrStreamKeySize.h"
#include "CdrStreamKeyExt.h"
#include "CdrStreamKeyFlags.h"
#include "CdrStreamDataTypeInfo.h"
#include "CdrStreamChecking.h"
#include "CdrStreamString.h"
#include "CdrStreamParamHeader.h"
#include "CdrStreamSerDes.h"
#include "CdrStreamXcdr1Opt.h"
#include "CdrStreamTryconstruct.h"
#include "CdrStreamSignedUnion.h"
#include "mem_ser.h"

#define DDS_DOMAINID1 0
#define DDS_DOMAINID2 1
#define DDS_CONFIG "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}<Discovery><ExternalDomainId>0</ExternalDomainId></Discovery>"

#define _C "0123456789"
#define RND_INT16 ((int16_t) ddsrt_random ())
#define RND_INT32 ((int32_t) ddsrt_random ())
#define RND_UINT32 (ddsrt_random ())
#define RND_CHAR (_C[ddsrt_random () % 10])
#define RND_CHAR4 RND_CHAR, RND_CHAR, RND_CHAR
#define RND_CHAR8 RND_CHAR4, RND_CHAR4
#define RND_STR32 (ddsrt_random () % 2 ? (char []){ 't', RND_CHAR4, 0 } : (char []){ 't', 'e', 's', 't', RND_CHAR8, RND_CHAR8, RND_CHAR8, RND_CHAR4, 0 })
#define RND_STR5 (ddsrt_random () % 2 ? (char []){ 't', RND_CHAR, 0 } : (char []){ 't', RND_CHAR4, 0 })

#define XCDR1 DDSI_RTPS_CDR_ENC_VERSION_1
#define XCDR2 DDSI_RTPS_CDR_ENC_VERSION_2

#define PAD4 32,0
#define PAD2 16,0
#define PAD1 8,0
#define PAD3 PAD1, PAD2
#define DHDR(...) 32,(SERSIZE(__VA_ARGS__)), __VA_ARGS__

#define CSEQ0 { ._length = 0, ._buffer = NULL }
#define CSEQ(type_, ...) { \
    ._length = DDSRT_COUNT_ARGS(__VA_ARGS__), \
    ._buffer = (type_ *)&(type_[]){ DDSRT_FOREACH_WRAP (IDENT, COMMA, __VA_ARGS__) } \
  }

#define UTF8(x_) 8,x_
#define STR0 32,1,UTF8(0)
#define STR(...) 32,(1+DDSRT_COUNT_ARGS(__VA_ARGS__)), DDSRT_FOREACH_WRAP(UTF8, COMMA, __VA_ARGS__), UTF8(0)
#define STRS(...) CSEQ(char *, __VA_ARGS__)
#define STRSB(...) CSEQ(CdrStreamString_string1, __VA_ARGS__)

#define UTF16(x_) 16,x_
#define WSTR0 32,0
#define WSTR(...) 32,(2*DDSRT_COUNT_ARGS(__VA_ARGS__)), DDSRT_FOREACH_WRAP(UTF16, COMMA, __VA_ARGS__)
#define WSTRS(...) CSEQ(wchar_t *, __VA_ARGS__)
#define WSTRSB(...) CSEQ(CdrStreamWstring_wstring1, __VA_ARGS__)

#define IDENT(x_) x_
#define FIRST(w_, v_) w_
#define PLUS() +
#define MAKE_SER(w_, v_) SER##w_(v_)
#define COMMA() ,
#define SERSIZE(...) ((DDSRT_FOREACH_PAIR_WRAP (FIRST, PLUS, __VA_ARGS__)) / 8)
#define CDR(...) SERSIZE(__VA_ARGS__), (uint8_t[]){ DDSRT_FOREACH_PAIR_WRAP (MAKE_SER, COMMA, __VA_ARGS__) }
#define ALIGNED_CDR_BUFFER(name_, size_) struct { uint32_t align; uint8_t data[size_]; } name_
#define ALIGNED_CDR_BUFFER_INIT(name_, ...) \
  ALIGNED_CDR_BUFFER (name_, sizeof ((uint8_t[]){ __VA_ARGS__ })) = { 0u, { __VA_ARGS__ } }

#define PHDR(pid,plen) 16,(pid),16,(plen)
#define PHDR_EXT(pid,plen) PHDR(DDS_XCDR1_PL_SHORT_PID_EXTENDED | DDS_XCDR1_PL_SHORT_FLAG_MU, 8), 32,(pid), 32,(plen)

typedef void * (*sample_empty) (void);
typedef void * (*sample_init) (void);
typedef bool (*keys_equal) (void *s1, void *s2);
typedef bool (*sample_equal) (void *s1, void *s2);
typedef void (*sample_free) (void *);
typedef void (*sample_free2) (void *, void *);

/**********************************************
 * Nested structs
 **********************************************/
static void * sample_init_nested (void)
{
  uint32_t *subf2 = ddsrt_malloc (sizeof (*subf2));
  *subf2 = RND_UINT32;
  TestIdl_MsgNested msg = {
            .msg_field1 = { .submsg_field1 = RND_UINT32 },
            .msg_field2 = { .submsg_field1 = RND_UINT32, .submsg_field2 = subf2, .submsg_field3 = { .submsg_field1 = RND_UINT32 } },
            .msg_field3 = { .submsg_field1 = RND_UINT32 } };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgNested));
}

static bool sample_equal_nested (void *s1, void *s2)
{
  TestIdl_MsgNested *msg1 = s1, *msg2 = s2;
  return msg1->msg_field1.submsg_field1 == msg2->msg_field1.submsg_field1
    && msg1->msg_field2.submsg_field1 == msg2->msg_field2.submsg_field1
    && *msg1->msg_field2.submsg_field2 == *msg2->msg_field2.submsg_field2
    && msg1->msg_field2.submsg_field3.submsg_field1 == msg2->msg_field2.submsg_field3.submsg_field1
    && msg1->msg_field3.submsg_field1 == msg2->msg_field3.submsg_field1;
}

static void sample_free_nested (void *s)
{
  TestIdl_MsgNested *msg = s;
  ddsrt_free (msg->msg_field2.submsg_field2);
  ddsrt_free (msg);
}

/**********************************************
 * String types
 **********************************************/
static void * sample_init_str (void)
{
  TestIdl_MsgStr *msg = ddsrt_calloc (1, sizeof (*msg));
  msg->msg_field1.str1 = ddsrt_strdup (RND_STR32);
  ddsrt_strlcpy (msg->msg_field1.str2, RND_STR5, sizeof (msg->msg_field1.str2));

  msg->msg_field1.strseq3[0] = ddsrt_strdup (RND_STR32);
  msg->msg_field1.strseq3[1] = ddsrt_strdup (RND_STR32);

  ddsrt_strlcpy (msg->msg_field1.strseq4[0], RND_STR5, sizeof (msg->msg_field1.strseq4[0]));
  ddsrt_strlcpy (msg->msg_field1.strseq4[1], RND_STR5, sizeof (msg->msg_field1.strseq4[1]));
  ddsrt_strlcpy (msg->msg_field1.strseq4[2], RND_STR5, sizeof (msg->msg_field1.strseq4[2]));

  return msg;
}

static bool sample_equal_str (void *s1, void *s2)
{
  TestIdl_MsgStr *msg1 = s1, *msg2 = s2;
  bool eq = true;
  for (int i = 0; i < 2 && eq; i++)
    if (strcmp (msg1->msg_field1.strseq3[i], msg2->msg_field1.strseq3[i]))
      eq = false;
  for (int i = 0; i < 3 && eq; i++)
    if (strcmp (msg1->msg_field1.strseq4[i], msg2->msg_field1.strseq4[i]))
      eq = false;
  return (eq
    && !strcmp (msg1->msg_field1.str1, msg2->msg_field1.str1)
    && !strcmp (msg1->msg_field1.str2, msg2->msg_field1.str2));
}

static void sample_free_str (void *s)
{
  TestIdl_MsgStr *msg = s;
  ddsrt_free (msg->msg_field1.str1);
  ddsrt_free (msg->msg_field1.strseq3[0]);
  ddsrt_free (msg->msg_field1.strseq3[1]);
  ddsrt_free (msg);
}

/**********************************************
 * Unions
 **********************************************/
static void * sample_init_union (void)
{
  TestIdl_MsgUnion msg = { .msg_field1 = TestIdl_KIND1_1, .msg_field2 = TestIdl_KIND2_10, .msg_field3._d = TestIdl_KIND3_1, .msg_field3._u.field2 = TestIdl_KIND2_6 };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgUnion));
}

static bool sample_equal_union (void *s1, void *s2)
{
  TestIdl_MsgUnion *msg1 = s1, *msg2 = s2;
  return msg1->msg_field1 == msg2->msg_field1
    && msg1->msg_field2 == msg2->msg_field2
    && msg1->msg_field3._d == msg2->msg_field3._d
    && msg1->msg_field3._u.field2 == msg2->msg_field3._u.field2;
}

static void sample_free_union (void *s)
{
  ddsrt_free (s);
}

/**********************************************
 * Recursive types
 **********************************************/

// FIXME: IDLC fails with memory leaks because of the recursion

struct TestIdl_SubMsgRecursive;

typedef struct TestIdl_SubMsgRecursive_submsg_field2_seq
{
  uint32_t _maximum;
  uint32_t _length;
  struct TestIdl_SubMsgRecursive *_buffer;
  bool _release;
} TestIdl_SubMsgRecursive_submsg_field2_seq;

typedef struct TestIdl_SubMsgRecursive
{
  uint32_t submsg_field1;
  TestIdl_SubMsgRecursive_submsg_field2_seq submsg_field2;
  int32_t submsg_field3;
} TestIdl_SubMsgRecursive;

typedef struct TestIdl_MsgRecursive
{
  uint32_t msg_field1;
  TestIdl_SubMsgRecursive msg_field2;
  int32_t msg_field3;
} TestIdl_MsgRecursive;

static const uint32_t TestIdl_MsgRecursive_ops [] =
{
  // MsgRecursive
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (TestIdl_MsgRecursive, msg_field1),
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (TestIdl_MsgRecursive, msg_field2), (3u << 16u) + 6u,   // SubMsg
  DDS_OP_ADR | DDS_OP_TYPE_4BY | DDS_OP_FLAG_SGN, offsetof (TestIdl_MsgRecursive, msg_field3),
  DDS_OP_RTS,

  // SubMsgRecursive
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (TestIdl_SubMsgRecursive, submsg_field1),
  DDS_OP_ADR | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU, offsetof (TestIdl_SubMsgRecursive, submsg_field2), sizeof (TestIdl_SubMsgRecursive), (6u << 16u) + 4u,   // sequence<SubMsgRecursive>
    DDS_OP_JSR | (65536 - 6), DDS_OP_RTS,   // SubMsgRecursive
  DDS_OP_ADR | DDS_OP_TYPE_4BY | DDS_OP_FLAG_SGN, offsetof (TestIdl_SubMsgRecursive, submsg_field3),
  DDS_OP_RTS
};

const dds_topic_descriptor_t TestIdl_MsgRecursive_desc = { sizeof (TestIdl_MsgRecursive), 4u, 0u, 0u, "TestIdl::MsgRecursive", NULL, 18, TestIdl_MsgRecursive_ops, "" };

static void * sample_init_recursive (void)
{
  uint32_t sseqsz = RND_UINT32 % 1024;
  TestIdl_SubMsgRecursive *sseq = ddsrt_malloc (sseqsz * sizeof (*sseq));
  for (uint32_t n = 0; n < sseqsz; n++)
    sseq[n] = (TestIdl_SubMsgRecursive) { .submsg_field1 = RND_UINT32, .submsg_field3 = RND_INT32 };
  TestIdl_SubMsgRecursive_submsg_field2_seq seq = { ._length = sseqsz, ._maximum = sseqsz, ._buffer = sseq };
  TestIdl_SubMsgRecursive s1 = { .submsg_field1 = RND_UINT32, .submsg_field2 = seq, .submsg_field3 = RND_INT32 };
  TestIdl_MsgRecursive msg = { .msg_field1 = RND_UINT32, .msg_field2 = s1, .msg_field3 = RND_INT32};
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgRecursive));
}

static bool sample_equal_recursive_field2 (TestIdl_SubMsgRecursive *s1, TestIdl_SubMsgRecursive *s2)
{
  if (s1->submsg_field1 != s2->submsg_field1
    || s1->submsg_field2._length != s2->submsg_field2._length
    || s1->submsg_field3 != s2->submsg_field3)
    return false;

  for (uint32_t n = 0; n < s1->submsg_field2._length; n++)
    if (!sample_equal_recursive_field2 (&s1->submsg_field2._buffer[n], &s2->submsg_field2._buffer[n]))
      return false;

  return true;
}

static bool sample_equal_recursive (void *s1, void *s2)
{
  TestIdl_MsgRecursive *msg1 = s1, *msg2 = s2;
  return (msg1->msg_field1 == msg2->msg_field1
    && sample_equal_recursive_field2 (&msg1->msg_field2, &msg2->msg_field2)
    && msg1->msg_field3 == msg2->msg_field3);
}

static void sample_free_recursive (void *s)
{
  TestIdl_MsgRecursive *msg = s;
  ddsrt_free (msg->msg_field2.submsg_field2._buffer);
  ddsrt_free (s);
}

/**********************************************
 * External fields
 **********************************************/
static void * sample_init_ext (void)
{
  TestIdl_MsgExt *msg = ddsrt_malloc (sizeof (*msg));
  msg->f1 = ddsrt_strdup (RND_STR32);

  msg->f2 = ddsrt_malloc (sizeof (*msg->f2));
  ddsrt_strlcpy (*msg->f2, RND_STR32, sizeof (*msg->f2));

  msg->f3 = ddsrt_malloc (sizeof (*msg->f3));
  msg->f3->b1 = ddsrt_malloc (sizeof (*msg->f3->b1));
  *msg->f3->b1 = RND_INT32;

  msg->f4 = ddsrt_malloc (sizeof (*msg->f4));
  (*msg->f4)[0] = RND_INT16;
  (*msg->f4)[1] = RND_INT16;
  (*msg->f4)[2] = RND_INT16;

  msg->f5 = ddsrt_malloc (sizeof (*msg->f5));
  uint32_t seqsz5 = RND_UINT32 % 255;
  msg->f5->_length = msg->f5->_maximum = seqsz5;
  msg->f5->_buffer = ddsrt_malloc (seqsz5 * sizeof (*msg->f5->_buffer));
  msg->f5->_release = true;
  for (uint32_t n = 0; n < seqsz5; n++)
    msg->f5->_buffer[n] = RND_INT16;

  msg->f6 = ddsrt_malloc (sizeof (*msg->f6));
  uint32_t seqsz6 = RND_UINT32 % 255;
  msg->f6->_length = msg->f6->_maximum = seqsz6;
  msg->f6->_buffer = ddsrt_malloc (seqsz6 * sizeof (*msg->f6->_buffer));
  msg->f6->_release = true;
  for (uint32_t n = 0; n < seqsz6; n++)
  {
    msg->f6->_buffer[n].b1 = ddsrt_malloc (sizeof (*msg->f6->_buffer[n].b1));
    *msg->f6->_buffer[n].b1 = RND_INT32;
  }

  return msg;
}

static bool sample_equal_ext (void *s1, void *s2)
{
  TestIdl_MsgExt *msg1 = s1, *msg2 = s2;

  if (msg1->f5->_length != msg2->f5->_length)
    return false;
  for (uint32_t n = 0; n < msg1->f5->_length; n++)
    if (msg1->f5->_buffer[n] != msg2->f5->_buffer[n])
      return false;

  if (msg1->f6->_length != msg2->f6->_length)
    return false;
  for (uint32_t n = 0; n < msg1->f6->_length; n++)
    if (*msg1->f6->_buffer[n].b1 != *msg2->f6->_buffer[n].b1)
      return false;

  return
    !strcmp (msg1->f1, msg2->f1)
    && !strcmp (*msg1->f2, *msg2->f2)
    && *msg1->f3->b1 == *msg2->f3->b1
    && (*msg1->f4)[0] == (*msg2->f4)[0]
    && (*msg1->f4)[1] == (*msg2->f4)[1]
    && (*msg1->f4)[2] == (*msg2->f4)[2];
}

static void sample_free_ext (void *s)
{
  dds_stream_free_sample (s, &dds_cdrstream_default_allocator, TestIdl_MsgExt_desc.m_ops);
  ddsrt_free (s);
}

/**********************************************
 * Optional fields
 **********************************************/
static void * sample_init_opt (void)
{
  TestIdl_MsgOpt *msg = ddsrt_calloc (1, sizeof (*msg));

  if (RND_INT32 % 2)
  {
    msg->f1 = ddsrt_malloc (sizeof (*msg->f1));
    *msg->f1 = RND_INT32;
  }
  if (RND_INT32 % 2)
    msg->f2 = ddsrt_strdup (RND_STR32);
  if (RND_INT32 % 2)
  {
    msg->f3 = ddsrt_calloc (1, sizeof (*msg->f3));
    if (RND_INT32 % 2)
    {
      msg->f3->b1 = ddsrt_malloc (sizeof (*msg->f3->b1));
      *msg->f3->b1 = (RND_INT32 % 2);
    }
  }
  if (RND_INT32 % 2)
  {
    msg->f4 = ddsrt_malloc (sizeof (*msg->f4));
    ddsrt_strlcpy (*msg->f4, RND_STR32, sizeof (*msg->f4));
  }
  if (RND_INT32 % 2)
  {
    msg->f5 = ddsrt_malloc (sizeof (*msg->f5));
    (*msg->f5)[0] = RND_INT32;
    (*msg->f5)[1] = RND_INT32;
    (*msg->f5)[2] = RND_INT32;
  }
  if (RND_INT32 % 2)
  {
    msg->f6 = ddsrt_malloc (sizeof (*msg->f6));
    uint32_t seqsz6 = RND_UINT32 % 255;
    msg->f6->_length = msg->f6->_maximum = seqsz6;
    msg->f6->_buffer = ddsrt_calloc (seqsz6, sizeof (*msg->f6->_buffer));
    msg->f6->_release = true;
    for (uint32_t n = 0; n < seqsz6; n++)
    {
      if (RND_INT32 % 2)
      {
        msg->f6->_buffer[n].b1 = ddsrt_malloc (sizeof (*msg->f6->_buffer[n].b1));
        *msg->f6->_buffer[n].b1 = RND_INT32;
      }
    }
  }
  return msg;
}

static bool sample_equal_opt (void *s1, void *s2)
{
  TestIdl_MsgOpt *msg1 = s1, *msg2 = s2;

  if (((msg1->f1 == NULL && msg2->f1 != NULL) || (msg1->f1 != NULL && msg2->f1 == NULL))
      || ((msg1->f2 == NULL && msg2->f2 != NULL) || (msg1->f2 != NULL && msg2->f2 == NULL))
      || ((msg1->f3 == NULL && msg2->f3 != NULL) || (msg1->f3 != NULL && msg2->f3 == NULL))
      || (msg1->f3 != NULL && ((msg1->f3->b1 == NULL && msg2->f3->b1 != NULL) || (msg1->f3->b1 != NULL && msg2->f3->b1 == NULL)))
      || ((msg1->f4 == NULL && msg2->f4 != NULL) || (msg1->f4 != NULL && msg2->f4 == NULL))
      || ((msg1->f5 == NULL && msg2->f5 != NULL) || (msg1->f5 != NULL && msg2->f5 == NULL))
      || ((msg1->f6 == NULL && msg2->f6 != NULL) || (msg1->f6 != NULL && msg2->f6 == NULL)))
    return false;

  if (msg1->f6 != NULL)
  {
    if (msg1->f6->_length != msg2->f6->_length)
      return false;
    for (uint32_t n = 0; n < msg1->f6->_length; n++)
    {
      if ((msg1->f6->_buffer[n].b1 == NULL && msg2->f6->_buffer[n].b1 != NULL) || (msg1->f6->_buffer[n].b1 != NULL && msg2->f6->_buffer[n].b1 == NULL))
        return false;
      if (msg1->f6->_buffer[n].b1 != NULL && *msg1->f6->_buffer[n].b1 != *msg2->f6->_buffer[n].b1)
        return false;
    }
  }

  return
    (msg1->f1 == NULL || *msg1->f1 == *msg2->f1)
    && (msg1->f2 == NULL || !strcmp (msg1->f2, msg2->f2))
    && (msg1->f3 == NULL || msg1->f3->b1 == NULL || *msg1->f3->b1 == *msg2->f3->b1)
    && (msg1->f4 == NULL || !strcmp (*msg1->f4, *msg2->f4))
    && (msg1->f5 == NULL || ((*msg1->f5)[0] == (*msg2->f5)[0] && (*msg1->f5)[1] == (*msg2->f5)[1] && (*msg1->f5)[2] == (*msg2->f5)[2]));
}

static void sample_free_opt (void *s)
{
  dds_stream_free_sample (s, &dds_cdrstream_default_allocator, TestIdl_MsgOpt_desc.m_ops);
  ddsrt_free (s);
}

/**********************************************
 * Appendable types
 **********************************************/
static void * sample_init_appendable (void)
{
  TestIdl_AppendableSubMsg2 sseq[] = { { .submsg2_field1 = 111, .submsg2_field2 = 222 }, { .submsg2_field1 = 333, .submsg2_field2 = 444 } };
  TestIdl_AppendableUnion0 useq[] = { { ._d = 0, ._u.field1 = 555 }, { ._d = 1, ._u.field2 = -555 }, { ._d = 0, ._u.field1 = 666 } };
  TestIdl_MsgAppendable msg = {
          .msg_field1 = { .submsg1_field1 = 1100, .submsg1_field2 = "test0123" },
          .msg_field2 = { .submsg2_field1 = 2100, .submsg2_field2 = 2200 },
          .msg_field3 = { ._length = 2, ._maximum = 2, ._buffer = ddsrt_memdup (sseq, 2 * sizeof (TestIdl_AppendableSubMsg2)) },
          .msg_field4 = { ._d = 1, ._u.field2 = -10 },
          .msg_field5 = { ._length = 3, ._maximum = 3, ._buffer = ddsrt_memdup (useq, 3 * sizeof (TestIdl_AppendableUnion0)) }
  };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgAppendable));
}

static bool sample_equal_appendable_TestIdl_AppendableSubMsg2_seq (dds_sequence_TestIdl_AppendableSubMsg2 *s1, dds_sequence_TestIdl_AppendableSubMsg2 *s2)
{
  if (s1->_length != s2->_length)
    return false;
  for (uint32_t n = 0; n < s1->_length; n++)
  {
    if (s1->_buffer[n].submsg2_field1 != s2->_buffer[n].submsg2_field1
      || s1->_buffer[n].submsg2_field2 != s2->_buffer[n].submsg2_field2)
      return false;
  }
  return true;
}

static bool sample_equal_appendable_TestIdl_AppendableUnion0_seq (dds_sequence_TestIdl_AppendableUnion0 *s1, dds_sequence_TestIdl_AppendableUnion0 *s2)
{
  if (s1->_length != s2->_length)
    return false;
  for (uint32_t n = 0; n < s1->_length; n++)
  {
    if (s1->_buffer[n]._d != s2->_buffer[n]._d
      || s1->_buffer[n]._u.field1 != s2->_buffer[n]._u.field1)
      return false;
  }
  return true;
}

static bool sample_equal_appendable (void *s1, void *s2)
{
  TestIdl_MsgAppendable *msg1 = (TestIdl_MsgAppendable *) s1, *msg2 = (TestIdl_MsgAppendable *) s2;
  return (
    msg1->msg_field1.submsg1_field1 == msg2->msg_field1.submsg1_field1
    && !strcmp (msg1->msg_field1.submsg1_field2, msg2->msg_field1.submsg1_field2)
    && msg1->msg_field2.submsg2_field1 == msg2->msg_field2.submsg2_field1
    && msg1->msg_field2.submsg2_field2 == msg2->msg_field2.submsg2_field2
    && sample_equal_appendable_TestIdl_AppendableSubMsg2_seq (&msg1->msg_field3, &msg2->msg_field3)
    && msg1->msg_field4._d == msg2->msg_field4._d
    && msg1->msg_field4._u.field2 == msg2->msg_field4._u.field2
    && sample_equal_appendable_TestIdl_AppendableUnion0_seq (&msg1->msg_field5, &msg2->msg_field5)
  );
}

static void sample_free_appendable (void *s)
{
  TestIdl_MsgAppendable *msg = (TestIdl_MsgAppendable *) s;
  ddsrt_free (msg->msg_field3._buffer);
  ddsrt_free (msg->msg_field5._buffer);
  ddsrt_free (s);
}

/**********************************************
 * Keys in nested (appendable/mutable) types
 **********************************************/
static void * sample_empty_keysnested (void)
{
  TestIdl_MsgKeysNested *msg = ddsrt_calloc (1, sizeof (*msg));
  return msg;
}

static void * sample_init_keysnested (void)
{
  TestIdl_SubMsgKeysNested sseq[] = { { .submsg_field1 = 2100, .submsg_field2 = 2200, .submsg_field3 = 2300, .submsg_field4.submsg2_field1 = 2310, .submsg_field4.submsg2_field2 = 2320 },
      { .submsg_field1 = 2101, .submsg_field2 = 2201, .submsg_field3 = 2301, .submsg_field4.submsg2_field1 = 2411, .submsg_field4.submsg2_field2 = 2412 } };
  TestIdl_MsgKeysNested msg = {
          .msg_field1 = { .submsg_field1 = 1100, .submsg_field2 = 1200, .submsg_field3 = 1300, .submsg_field4.submsg2_field1 = 1410, .submsg_field4.submsg2_field2 = 1420 },
          .msg_field2 = { ._length = 2, ._maximum = 2, ._buffer = ddsrt_memdup (sseq, 2 * sizeof (TestIdl_SubMsgKeysNested)) }
  };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgKeysNested));
}

static bool keys_equal_keysnested (void *s1, void *s2)
{
  TestIdl_MsgKeysNested *msg1 = (TestIdl_MsgKeysNested *) s1, *msg2 = (TestIdl_MsgKeysNested *) s2;
  return
      msg1->msg_field1.submsg_field2 == msg2->msg_field1.submsg_field2
      && msg1->msg_field1.submsg_field3 == msg2->msg_field1.submsg_field3
      && msg1->msg_field1.submsg_field4.submsg2_field2 == msg2->msg_field1.submsg_field4.submsg2_field2;
}

static bool sample_equal_keysnested_TestIdl_SubMsgKeysNested (TestIdl_SubMsgKeysNested *s1, TestIdl_SubMsgKeysNested *s2)
{
  return (s1->submsg_field1 == s2->submsg_field1
    && s1->submsg_field2 == s2->submsg_field2
    && s1->submsg_field3 == s2->submsg_field3
    && s1->submsg_field4.submsg2_field1 == s2->submsg_field4.submsg2_field1
    && s1->submsg_field4.submsg2_field2 == s2->submsg_field4.submsg2_field2);
}

static bool sample_equal_keysnested (void *s1, void *s2)
{
  TestIdl_MsgKeysNested *msg1 = (TestIdl_MsgKeysNested *) s1, *msg2 = (TestIdl_MsgKeysNested *) s2;
  if (!sample_equal_keysnested_TestIdl_SubMsgKeysNested (&msg1->msg_field1, &msg2->msg_field1)
    || msg1->msg_field2._length != msg2->msg_field2._length)
    return false;
  for (uint32_t n = 0; n < msg1->msg_field2._length; n++)
  {
    if (!sample_equal_keysnested_TestIdl_SubMsgKeysNested (&msg1->msg_field2._buffer[n], &msg2->msg_field2._buffer[n]))
      return false;
  }
  return true;
}

static void sample_free_keysnested (void *s)
{
  TestIdl_MsgKeysNested *msg = (TestIdl_MsgKeysNested *) s;
  ddsrt_free (msg->msg_field2._buffer);
  ddsrt_free (s);
}

/**********************************************
 * Arrays
 **********************************************/
static void * sample_init_arr (void)
{
  TestIdl_MsgArr msg = {
    .msg_field1 = { 1, 2 },
    .msg_field2 = { { .field1 = 111, .field2 = 222 }, { .field1 = 333, .field2 = 444 } },
    .msg_field3 = { { ._d = 0, ._u.union_field1 = 1 }, { ._d = 1, ._u.union_field2 = 2 } }
  };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgArr));
}

static bool sample_equal_arr (void *s1, void *s2)
{
  TestIdl_MsgArr *msg1 = s1, *msg2 = s2;
  return (msg1->msg_field1[0] == msg2->msg_field1[0]
    && msg1->msg_field1[1] == msg2->msg_field1[1]
    && msg1->msg_field2[0].field1 == msg2->msg_field2[0].field1
    && msg1->msg_field2[0].field2 == msg2->msg_field2[0].field2
    && msg1->msg_field2[1].field1 == msg2->msg_field2[1].field1
    && msg1->msg_field2[1].field2 == msg2->msg_field2[1].field2
    && msg1->msg_field3[0]._d == msg2->msg_field3[0]._d
    && msg1->msg_field3[0]._u.union_field1 == msg2->msg_field3[0]._u.union_field1
    && msg1->msg_field3[1]._d == msg2->msg_field3[1]._d
    && msg1->msg_field3[1]._u.union_field2 == msg2->msg_field3[1]._u.union_field2
  );
}

static void sample_free_arr (void *s)
{
  TestIdl_MsgArr *msg = s;
  ddsrt_free (msg);
}

/**********************************************
 * Appendable types: structs
 **********************************************/
static void * sample_init_appendstruct1 (void)
{
  TestIdl_MsgAppendStruct1 msg = { .msg_field1 = 1, .msg_field3 = 3 };
  msg.msg_field2 = ddsrt_malloc (sizeof (*msg.msg_field2));
  msg.msg_field2->submsg_field1 = 11;
  msg.msg_field2->submsg_field2 = 22;
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgAppendStruct1));
}

static void * sample_init_appendstruct2 (void)
{
  TestIdl_MsgAppendStruct2 msg = { .msg_field1 = 101, .msg_field3 = 103 };
  msg.msg_field2 = ddsrt_malloc (sizeof (*msg.msg_field2));
  msg.msg_field2->submsg_field1 = 1011;
  msg.msg_field2->submsg_field2 = 1022;
  for (uint32_t n = 0; n < 10000; n++)
  {
    msg.msg_field2->submsg_field3[n] = 1 + n;
    msg.msg_field4[n] = 1 + n;
  }
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgAppendStruct2));
}

static bool sample_equal_appendstruct1 (void *s_wr, void *s_rd)
{
  TestIdl_MsgAppendStruct1 *msg_wr = s_wr;
  TestIdl_MsgAppendStruct2 *msg_rd = s_rd;
  bool eq = true;
  for (int n = 0; n < 10000 && eq; n++)
    eq = msg_rd->msg_field2->submsg_field3[n] == 0 && msg_rd->msg_field4[n] == 0;
  return eq
    && msg_wr->msg_field1 == msg_rd->msg_field1
    && msg_wr->msg_field2->submsg_field1 == msg_rd->msg_field2->submsg_field1
    && msg_wr->msg_field2->submsg_field2 == msg_rd->msg_field2->submsg_field2
    && msg_wr->msg_field3 == msg_rd->msg_field3
  ;
}

static bool sample_equal_appendstruct2 (void *s_wr, void *s_rd)
{
  TestIdl_MsgAppendStruct2 *msg_wr = s_wr;
  TestIdl_MsgAppendStruct1 *msg_rd = s_rd;
  return
    msg_wr->msg_field1 == msg_rd->msg_field1
    && msg_wr->msg_field2->submsg_field1 == msg_rd->msg_field2->submsg_field1
    && msg_wr->msg_field2->submsg_field2 == msg_rd->msg_field2->submsg_field2
    && msg_wr->msg_field3 == msg_rd->msg_field3
  ;
}

static void sample_free_appendstruct (void *p1, void *p2)
{
  TestIdl_MsgAppendStruct1 *s1 = p1;
  TestIdl_MsgAppendStruct2 *s2 = p2;
  ddsrt_free (s1->msg_field2);
  ddsrt_free (s2->msg_field2);
  ddsrt_free (s1);
  ddsrt_free (s2);
}

/**********************************************
 * Appendable types: default values for types
 **********************************************/
static void * sample_init_appenddefaults1 (void)
{
  TestIdl_MsgAppendDefaults1 msg = { .msg_field1 = 123 };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgAppendDefaults1));
}

static void * sample_init_appenddefaults2 (void)
{
  TestIdl_MsgAppendDefaults2 msg;
  memset (&msg, 0xff, sizeof (msg));
  msg.msg_field_str = NULL;
  msg.msg_field_bstr[0] = '\0';
  msg.msg_field_su8._length = 0;
  msg.msg_field_ssubm._length = 0;
  msg.msg_field_uni._d = 0;
  msg.msg_field_enum = TestIdl_APPEND_DEFAULTS_KIND2;
  msg.msg_field1 = 456;
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgAppendDefaults2));
}

static bool sample_equal_appenddefaults1 (void *s_wr, void *s_rd)
{
  TestIdl_MsgAppendDefaults1 *msg_wr = s_wr;
  TestIdl_MsgAppendDefaults2 *msg_rd = s_rd;
  return msg_wr->msg_field1 == msg_rd->msg_field1
    && msg_rd->msg_field_i8 == 0 && msg_rd->msg_field_u8 == 0
    && msg_rd->msg_field_i16 == 0 && msg_rd->msg_field_u16 == 0
    && msg_rd->msg_field_i32 == 0 && msg_rd->msg_field_u32 == 0
    && msg_rd->msg_field_i64 == 0 && msg_rd->msg_field_u64 == 0
    && msg_rd->msg_field_au8[0] == 0 && msg_rd->msg_field_au8[99] == 0
    && msg_rd->msg_field_au64[0] == 0 && msg_rd->msg_field_au64[99] == 0
    && msg_rd->msg_field_enum == TestIdl_APPEND_DEFAULTS_KIND1
    && msg_rd->msg_field_str != NULL && msg_rd->msg_field_str[0] == '\0'
    && msg_rd->msg_field_bstr[0] == '\0'
    && msg_rd->msg_field_uni._d == 0 && msg_rd->msg_field_uni._u.field1 == 0
    && msg_rd->msg_field_su8._length == 0
    && msg_rd->msg_field_subm.submsg_field1 == 0
    && msg_rd->msg_field_asubm[0].submsg_field1 == 0 && msg_rd->msg_field_asubm[99].submsg_field1 == 0
    && msg_rd->msg_field_ssubm._length == 0
  ;
}

static bool sample_equal_appenddefaults2 (void *s_wr, void *s_rd)
{
  TestIdl_MsgAppendDefaults2 *msg_wr = s_wr;
  TestIdl_MsgAppendDefaults1 *msg_rd = s_rd;
  return msg_wr->msg_field1 == msg_rd->msg_field1;
}

static void sample_free_appenddefaults (TestIdl_MsgAppendDefaults1 *s1, TestIdl_MsgAppendDefaults2 *s2)
{
  ddsrt_free (s1);
  ddsrt_free (s2->msg_field_str);
  ddsrt_free (s2);
}

static void sample_free_appenddefaults1 (void *s_wr, void *s_rd)
{
  sample_free_appenddefaults (s_wr, s_rd);
}

static void sample_free_appenddefaults2 (void *s_wr, void *s_rd)
{
  sample_free_appenddefaults (s_rd, s_wr);
}

/**********************************************
 * Mutable type
 **********************************************/
static void * sample_init_mutable1 (void)
{
  TestIdl_SubMsgMutable1 sseq[] = { { .submsg_field1 = 1001, .submsg_field2 = { 1002, 1003, 1004 } }, { .submsg_field1 = 1003, .submsg_field2 = { 1005, 1006, 1007 } } };
  dds_sequence_TestIdl_SubMsgMutable1 seq = { ._length = 2, ._maximum = 2, ._buffer = ddsrt_memdup (sseq, 2 * sizeof (TestIdl_SubMsgMutable1)) };
  TestIdl_MsgMutable1 msg = {
      .msg_field1 = 1,
      .msg_field2 = 2,
      .msg_field3 = { .submsg_field1 = 3, .submsg_field2 = { 4, 5, 6 } },
      .msg_field4 = { { .submsg_field1 = 10, .submsg_field2 = { 11, 12, 13 } }, { .submsg_field1 = 14, .submsg_field2 = { 15, 16, 17 } } },
      .msg_field5 = -5,
      .msg_field7 = 4.1,
      .msg_field8 = { .submsg_field1 = 8, .submsg_field2 = { 9, 10, 11 } },
      .msg_field10 = seq,
      .msg_field11 = 20
  };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgMutable1));
}

static void * sample_init_mutable2 (void)
{
  TestIdl_SubMsgMutable2 sseq[] = { { .submsg_field1 = 2001, .submsg_field2 = { 2002, 2003, 2004 } }, { .submsg_field1 = 2003, .submsg_field2 = { 2005, 2006, 2007 } } };
  dds_sequence_TestIdl_SubMsgMutable2 seq = { ._length = 2, ._maximum = 2, ._buffer = ddsrt_memdup (sseq, 2 * sizeof (TestIdl_SubMsgMutable2)) };
  TestIdl_SubMsgMutable2 sseq2[] = { { .submsg_field1 = 2001, .submsg_field2 = { 2002, 2003, 2004 } }, { .submsg_field1 = 2005, .submsg_field2 = { 2006, 2007, 2008 } }, { .submsg_field1 = 2009, .submsg_field2 = { 2010, 2011, 2012 } } };
  dds_sequence_TestIdl_SubMsgMutable2 seq2 = { ._length = 3, ._maximum = 3, ._buffer = ddsrt_memdup (sseq2, 3 * sizeof (TestIdl_SubMsgMutable2)) };
  TestIdl_MsgMutable2 msg = {
      .msg_field1 = 101,
      .msg_field2 = 102,
      .msg_field3 = { .submsg_field1 = 103, .submsg_field2 = { 104, 105, 106 } },
      .msg_field4 = { { .submsg_field1 = 1010, .submsg_field2 = { 1011, 1012, 1013 } }, { .submsg_field1 = 1014, .submsg_field2 = { 1015, 1016, 1017 } } },
      .msg_field6 = -106,
      .msg_field7 = 104.1,
      .msg_field9 = { .submsg_field1 = 109, .submsg_field2 = { 1010, 1011, 1012 } },
      .msg_field10 = seq,
      .msg_field11 = 254,
      .msg_field12 = seq2,
  };
  return ddsrt_memdup (&msg, sizeof (TestIdl_MsgMutable2));
}

static bool sample_equal_mutable1_intseq (uint32_t *seq1, uint32_t *seq2, uint32_t len)
{
  for (uint32_t n = 0; n < len; n++)
    if (seq1[n] != seq2[n])
      return false;
  return true;
}

static bool sample_equal_mutable_TestIdl_SubMsgMutable_seq (dds_sequence_TestIdl_SubMsgMutable1 *s1, dds_sequence_TestIdl_SubMsgMutable2 *s2)
{
  if (s1->_length != s2->_length)
    return false;
  for (uint32_t n = 0; n < s1->_length; n++)
  {
    if (s1->_buffer[n].submsg_field1 != s2->_buffer[n].submsg_field1
      || !sample_equal_mutable1_intseq (s1->_buffer[n].submsg_field2, s2->_buffer[n].submsg_field2, 3))
      return false;
  }
  return true;
}

static bool sample_equal_mutable1 (void *s_wr, void *s_rd)
{
  TestIdl_MsgMutable1 *msg_wr = s_wr;
  TestIdl_MsgMutable2 *msg_rd = s_rd;
  return msg_wr->msg_field1 == msg_rd->msg_field1
    && msg_wr->msg_field2 == msg_rd->msg_field2
    && msg_wr->msg_field3.submsg_field1 == msg_rd->msg_field3.submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field3.submsg_field2, msg_rd->msg_field3.submsg_field2, 3)
    && msg_wr->msg_field4[0].submsg_field1 == msg_rd->msg_field4[0].submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field4[0].submsg_field2, msg_rd->msg_field4[0].submsg_field2, 3)
      && msg_wr->msg_field4[1].submsg_field1 == msg_rd->msg_field4[1].submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field4[1].submsg_field2, msg_rd->msg_field4[1].submsg_field2, 3)
    && msg_rd->msg_field6 == 0
    && msg_wr->msg_field7 == msg_rd->msg_field7
    && msg_rd->msg_field9.submsg_field1 == 0 && msg_rd->msg_field9.submsg_field2[0] == 0 && msg_rd->msg_field9.submsg_field2[1] == 0 && msg_rd->msg_field9.submsg_field2[2] == 0
    && msg_wr->msg_field10._length == msg_rd->msg_field10._length
    && sample_equal_mutable_TestIdl_SubMsgMutable_seq (&msg_wr->msg_field10, &msg_rd->msg_field10)
    && msg_wr->msg_field11 == msg_rd->msg_field11
    && msg_rd->msg_field12._length == 0
  ;
}

static bool sample_equal_mutable2 (void *s_wr, void *s_rd)
{
  TestIdl_MsgMutable2 *msg_wr = s_wr;
  TestIdl_MsgMutable1 *msg_rd = s_rd;
  return msg_wr->msg_field1 == msg_rd->msg_field1
    && msg_wr->msg_field2 == msg_rd->msg_field2
    && msg_wr->msg_field3.submsg_field1 == msg_rd->msg_field3.submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field3.submsg_field2, msg_rd->msg_field3.submsg_field2, 3)
    && msg_wr->msg_field4[0].submsg_field1 == msg_rd->msg_field4[0].submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field4[0].submsg_field2, msg_rd->msg_field4[0].submsg_field2, 3)
      && msg_wr->msg_field4[1].submsg_field1 == msg_rd->msg_field4[1].submsg_field1 && sample_equal_mutable1_intseq (msg_wr->msg_field4[1].submsg_field2, msg_rd->msg_field4[1].submsg_field2, 3)
    && msg_rd->msg_field5 == 0
    && msg_wr->msg_field7 == msg_rd->msg_field7
    && msg_rd->msg_field8.submsg_field1 == 0 && msg_rd->msg_field8.submsg_field2[0] == 0 && msg_rd->msg_field8.submsg_field2[1] == 0 && msg_rd->msg_field8.submsg_field2[2] == 0
    && msg_wr->msg_field10._length == msg_rd->msg_field10._length
    && sample_equal_mutable_TestIdl_SubMsgMutable_seq (&msg_rd->msg_field10, &msg_wr->msg_field10)
    && msg_wr->msg_field11 == msg_rd->msg_field11
  ;
}

static void sample_free_mutable (TestIdl_MsgMutable1 *s1, TestIdl_MsgMutable2 *s2)
{
  ddsrt_free (s1->msg_field10._buffer);
  ddsrt_free (s2->msg_field10._buffer);
  ddsrt_free (s2->msg_field12._buffer);
  ddsrt_free (s1);
  ddsrt_free (s2);
}

static void sample_free_mutable1 (void *s_wr, void *s_rd)
{
  sample_free_mutable (s_wr, s_rd);
}

static void sample_free_mutable2 (void *s_wr, void *s_rd)
{
  sample_free_mutable (s_rd, s_wr);
}


/**********************************************
 * Generic implementation and tests
 **********************************************/

static dds_entity_t d1, d2, tp1, tp2, dp1, dp2, rd, wr;

static void cdrstream_init (void)
{
  char * conf = ddsrt_expand_envvars (DDS_CONFIG, DDS_DOMAINID1);
  d1 = dds_create_domain (DDS_DOMAINID1, conf);
  CU_ASSERT_GT_FATAL (d1, 0);
  ddsrt_free (conf);
  conf = ddsrt_expand_envvars (DDS_CONFIG, DDS_DOMAINID2);
  d2 = dds_create_domain (DDS_DOMAINID2, conf);
  CU_ASSERT_GT_FATAL (d2, 0);
  ddsrt_free (conf);

  dp1 = dds_create_participant (DDS_DOMAINID1, NULL, NULL);
  CU_ASSERT_GT_FATAL (dp1, 0);
  dp2 = dds_create_participant (DDS_DOMAINID2, NULL, NULL);
  CU_ASSERT_GT_FATAL (dp2, 0);
}

static void entity_init (const dds_topic_descriptor_t *desc, dds_data_representation_id_t data_representation, bool exp_rd_wr_fail)
{
  char topicname[100];
  create_unique_topic_name ("ddsc_cdrstream", topicname, sizeof topicname);

  tp1 = dds_create_topic (dp1, desc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp1, 0);
  tp2 = dds_create_topic (dp2, desc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp2, 0);

  dds_qos_t *qos = dds_create_qos ();
  dds_qset_history(qos, DDS_HISTORY_KEEP_ALL, DDS_LENGTH_UNLIMITED);
  dds_qset_durability(qos, DDS_DURABILITY_TRANSIENT_LOCAL);
  dds_qset_reliability(qos, DDS_RELIABILITY_RELIABLE, DDS_INFINITY);
  dds_qset_data_representation (qos, 1, (dds_data_representation_id_t[]) { data_representation });

  rd = dds_create_reader (dp2, tp2, qos, NULL);
  CU_ASSERT_FATAL ((!exp_rd_wr_fail && rd > 0) || (exp_rd_wr_fail && rd <= 0));
  wr = dds_create_writer (dp1, tp1, qos, NULL);
  CU_ASSERT_FATAL ((!exp_rd_wr_fail && wr > 0) || (exp_rd_wr_fail && wr <= 0));
  if (!exp_rd_wr_fail)
    sync_reader_writer (dp2, rd, dp1, wr);
  dds_delete_qos (qos);
}

static void cdrstream_fini (void)
{
  dds_delete (d1);
  dds_delete (d2);
}

#define D(n) TestIdl_Msg ## n ## _desc
#define E(n) sample_empty_ ## n
#define I(n) sample_init_ ## n
#define K(n) keys_equal_ ## n
#define C(n) sample_equal_ ## n
#define F(n) sample_free_ ## n

CU_Test (ddsc_cdrstream, ser_des, .init = cdrstream_init, .fini = cdrstream_fini)
{
  const struct {
    const char *descr;
    bool test_xcdr1;
    const dds_topic_descriptor_t *desc;
    sample_empty sample_empty_fn;
    sample_init sample_init_fn;
    keys_equal keys_equal_fn;
    sample_equal sample_equal_fn;
    sample_free sample_free_fn;
  } tests[] = {
    { "nested structs", true, &D(Nested), 0, I(nested), 0,C(nested), F(nested) },
    { "string types", true, &D(Str), 0, I(str), 0, C(str), F(str) },
    { "unions", true, &D(Union), 0, I(union), 0, C(union), F(union) },
    { "recursive", true, &D(Recursive), 0, I(recursive), 0, C(recursive), F(recursive) },
    { "appendable", false, &D(Appendable), 0, I(appendable), 0, C(appendable), F(appendable) },
    { "keys nested", false, &D(KeysNested), E(keysnested), I(keysnested), K(keysnested), C(keysnested), F(keysnested) },
    { "arrays", true, &D(Arr), 0, I(arr), 0, C(arr), F(arr) },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    for (uint32_t x = 0; x <= (tests[i].test_xcdr1 ? 1u : 0u); x++)
    {
      dds_return_t ret;
      tprintf ("Running test ser_des: %s, XCDR%d\n", tests[i].descr, x ? 1 : 2);

      entity_init (tests[i].desc, x ? DDS_DATA_REPRESENTATION_XCDR1 : DDS_DATA_REPRESENTATION_XCDR2, false);
      dds_set_status_mask (rd, DDS_DATA_AVAILABLE_STATUS);
      dds_entity_t ws = dds_create_waitset (dp2);
      ret = dds_waitset_attach (ws, rd, rd);
      CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);

      void * msg = tests[i].sample_init_fn ();

      ret = dds_write (wr, msg);
      CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
      if (tests[i].desc->m_nkeys > 0)
      {
        assert (tests[i].sample_empty_fn);
        assert (tests[i].keys_equal_fn);
        void * key_data = tests[i].sample_empty_fn ();
        dds_instance_handle_t ih = dds_lookup_instance (wr, msg);
        CU_ASSERT_NEQ_FATAL (ih, 0);
        ret = dds_instance_get_key(wr, ih, key_data);
        CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
        bool eq = tests[i].keys_equal_fn (msg, key_data);
        CU_ASSERT_FATAL (eq);
        tests[i].sample_free_fn (key_data);
      }

      dds_attach_t triggered;
      ret = dds_waitset_wait (ws, &triggered, 1, DDS_SECS(5));
      CU_ASSERT_EQ_FATAL (ret, 1);

      void * rds[1] = { NULL };
      dds_sample_info_t si[1];
      ret = dds_read (rd, rds, si, 1, 1);
      CU_ASSERT_EQ_FATAL (ret, 1);
      bool eq = tests[i].sample_equal_fn (msg, rds[0]);
      CU_ASSERT_FATAL (eq);
      dds_return_loan (rd, rds, 1);

      /* In case type has keys, write a dispose so that write key
        and read key code from cdrstream serializer is used */
      if (tests[i].desc->m_nkeys > 0)
      {
        ret = dds_dispose (wr, msg);
        CU_ASSERT_EQ_FATAL (ret, 0);
        ret = dds_waitset_wait (ws, &triggered, 1, DDS_SECS(5));
        CU_ASSERT_EQ_FATAL (ret, 1);
        ret = dds_read (rd, rds, si, 1, 1);
        CU_ASSERT_EQ_FATAL (ret, 1);
        CU_ASSERT_EQ_FATAL (si->instance_state, DDS_NOT_ALIVE_DISPOSED_INSTANCE_STATE);
        dds_return_loan (rd, rds, 1);
      }

      // cleanup
      tests[i].sample_free_fn (msg);
    }
  }
}

#define NUM_SAMPLES 10
CU_Test (ddsc_cdrstream, ser_des_multiple, .init = cdrstream_init, .fini = cdrstream_fini)
{
  const struct {
    const char *descr;
    bool test_xcdr1;
    const dds_topic_descriptor_t *desc;
    sample_init sample_init_fn;
    sample_equal sample_equal_fn;
    sample_free sample_free_fn;
  } tests[] = {
    { "nested structs", true, &D(Nested), I(nested), C(nested), F(nested) },
    { "string types", true, &D(Str), I(str), C(str), F(str) },
    { "unions", true, &D(Union), I(union), C(union), F(union) },
    { "recursive", true, &D(Recursive), I(recursive), C(recursive), F(recursive) },
    { "appendable", false, &D(Appendable), I(appendable), C(appendable), F(appendable) },
    { "keys nested", false, &D(KeysNested), I(keysnested), C(keysnested), F(keysnested) },
    { "arrays", true, &D(Arr), I(arr), C(arr), F(arr) },
    { "ext", true, &D(Ext), I(ext), C(ext), F(ext) },
    { "opt", true, &D(Opt), I(opt), C(opt), F(opt) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    for (uint32_t x = 0; x <= (tests[i].test_xcdr1 ? 1u : 0u); x++)
    {
      dds_return_t ret;
      tprintf ("Running test ser_des_multiple: %s, XCDR%d\n", tests[i].descr, x ? 1 : 2);

      entity_init (tests[i].desc, x ? DDS_DATA_REPRESENTATION_XCDR1 : DDS_DATA_REPRESENTATION_XCDR2, false);

      void * rds[1] = { NULL };
      for (int n = 0; n < NUM_SAMPLES; n++)
      {
        void * msg = tests[i].sample_init_fn ();
        ret = dds_write (wr, msg);
        CU_ASSERT_EQ_FATAL (ret, DDS_RETCODE_OK);
        while (ret <= 0)
        {
          dds_sample_info_t si[1];
          if ((ret = dds_take (rd, rds, si, 1, 1)) > 0)
          {
            CU_ASSERT_EQ_FATAL (ret, 1);
            bool eq = tests[i].sample_equal_fn (msg, rds[0]);
            CU_ASSERT_FATAL (eq);
          }
          else
            dds_sleepfor (DDS_MSECS (10));
        }
        tests[i].sample_free_fn (msg);
      }
      dds_return_loan (rd, rds, 1);
    }
  }
}
#undef NUM_SAMPLES

CU_Test (ddsc_cdrstream, appendable_mutable, .init = cdrstream_init, .fini = cdrstream_fini)
{
  const struct {
    const char *descr;
    bool test_xcdr1;
    const dds_topic_descriptor_t *d1;
    const dds_topic_descriptor_t *d2;
    sample_init i1;
    sample_init i2;
    sample_equal e1;
    sample_equal e2;
    sample_free2 f1;
    sample_free2 f2;
  } tests[] = {
    { "appendable struct", true, &D(AppendStruct1), &D(AppendStruct2), I(appendstruct1), I(appendstruct2), C(appendstruct1), C(appendstruct2), F(appendstruct), F(appendstruct) },
    { "appendable defaults", true, &D(AppendDefaults1), &D(AppendDefaults2), I(appenddefaults1), I(appenddefaults2), C(appenddefaults1), C(appenddefaults2), F(appenddefaults1), F(appenddefaults2) },
    { "mutable", true, &D(Mutable1), &D(Mutable2), I(mutable1), I(mutable2), C(mutable1), C(mutable2), F(mutable1), F(mutable2) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    for (uint32_t x = 0; x <= (tests[i].test_xcdr1 ? 1u : 0u); x++)
    {
      for (int t = 0; t <= 1; t++)
      {
        tprintf ("Running test appendable_mutable: %s, XCDR%d, (run %d/2)\n", tests[i].descr, x ? 1 : 2, t + 1);

        const dds_topic_descriptor_t *topic_desc_wr = t ? tests[i].d2 : tests[i].d1;
        const dds_topic_descriptor_t *topic_desc_rd = t ? tests[i].d1 : tests[i].d2;

        /* Write data */
        dds_ostream_t os;
        os.m_buffer = NULL;
        os.m_index = 0;
        os.m_size = 0;
        os.m_xcdr_version = x ? DDSI_RTPS_CDR_ENC_VERSION_1 : DDSI_RTPS_CDR_ENC_VERSION_2;

        struct dds_cdrstream_desc desc_wr;
        dds_cdrstream_desc_from_topic_desc (&desc_wr, topic_desc_wr);
        const uint32_t supported_representations_wr = dds_stream_supported_data_representations (desc_wr.ops.ops);
        CU_ASSERT (x == 0 || (supported_representations_wr & DDS_DATA_REPRESENTATION_FLAG_XCDR1));

        void * msg_wr = t ? tests[i].i2 () : tests[i].i1 ();
        bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, msg_wr, &desc_wr);
        CU_ASSERT_FATAL (ret);

        /* Read data */
        dds_istream_t is;
        is.m_buffer = os.m_buffer;
        is.m_index = 0;
        is.m_size = os.m_index;
        is.m_xcdr_version = os.m_xcdr_version;

        struct dds_cdrstream_desc desc_rd;
        dds_cdrstream_desc_from_topic_desc (&desc_rd, topic_desc_rd);
        const uint32_t supported_representations_rd = dds_stream_supported_data_representations (desc_rd.ops.ops);
        CU_ASSERT (x == 0 || (supported_representations_rd & DDS_DATA_REPRESENTATION_FLAG_XCDR1));

        uint32_t act_size;
        void *cdr_copy = ddsrt_memdup (os.m_buffer, os.m_index);
        const enum dds_stream_normalize_result res = dds_stream_normalize (cdr_copy, os.m_index, false, os.m_xcdr_version, &desc_rd, false, &act_size);
        CU_ASSERT_FATAL (res == DDS_STREAM_NORMALIZE_SUCCESS);
        ddsrt_free (cdr_copy);

        void *msg_rd = ddsrt_calloc (1, desc_rd.size);
        dds_stream_read_sample (&is, msg_rd, &dds_cdrstream_default_allocator, &desc_rd);

        /* Check for expected result */
        bool eq = t ? tests[i].e2 (msg_wr, msg_rd) : tests[i].e1 (msg_wr, msg_rd);
        CU_ASSERT_FATAL (eq);

        /* print result */
        char buf[5000];
        is.m_index = 0;
        dds_stream_print_sample (&is, &desc_rd, buf, 5000);
        tprintf ("read sample: %s\n\n", buf);

        // cleanup
        t ? tests[i].f2 (msg_wr, msg_rd) : tests[i].f1 (msg_wr, msg_rd);
        dds_free (os.m_buffer);
        dds_cdrstream_desc_fini (&desc_wr, &dds_cdrstream_default_allocator);
        dds_cdrstream_desc_fini (&desc_rd, &dds_cdrstream_default_allocator);
      } // wr/rd topic
    } // xcdr1/2
  } // iterate over tests
}

#ifndef DDS_HAS_TYPE_DISCOVERY
static dds_topic_descriptor_t topic_descriptor_without_type_information (const dds_topic_descriptor_t *src)
{
  return (dds_topic_descriptor_t) {
    .m_size = src->m_size,
    .m_align = src->m_align,
    .m_flagset = src->m_flagset & ~DDS_TOPIC_XTYPES_METADATA,
    .m_nkeys = src->m_nkeys,
    .m_typename = src->m_typename,
    .m_keys = src->m_keys,
    .m_nops = src->m_nops,
    .m_ops = src->m_ops,
    .m_meta = src->m_meta,
    .restrict_data_representation = src->restrict_data_representation
  };
}
#endif

CU_TheoryDataPoints (ddsc_cdrstream, appendable_omitted_member) = {
  CU_DataPoints (dds_data_representation_id_t, DDS_DATA_REPRESENTATION_XCDR1, DDS_DATA_REPRESENTATION_XCDR1,
    DDS_DATA_REPRESENTATION_XCDR2, DDS_DATA_REPRESENTATION_XCDR2),
  CU_DataPoints (bool, false, true, false, true)
};

CU_Theory ((dds_data_representation_id_t representation, bool padded), ddsc_cdrstream, appendable_omitted_member,
  .init = cdrstream_init, .fini = cdrstream_fini)
{
  /* Separate domains force the sample through serialization and reception. */
  char topicname[100];
  create_unique_topic_name ("appendable_omitted_member", topicname, sizeof (topicname));
  const dds_topic_descriptor_t *wrdesc_src = padded ? &CdrStreamAppendable_padded_narrow_desc : &CdrStreamAppendable_narrow_desc;
#ifdef DDS_HAS_TYPE_DISCOVERY
  dds_topic_descriptor_t wrdesc = *wrdesc_src;
  dds_topic_descriptor_t rddesc = padded ? CdrStreamAppendable_padded_wide_desc : CdrStreamAppendable_wide_desc;
#else
  /* Each domain knows only its own type. Without type discovery, omit the
     metadata so matching uses the common type name instead of unresolved IDs. */
  dds_topic_descriptor_t wrdesc = topic_descriptor_without_type_information (wrdesc_src);
  dds_topic_descriptor_t rddesc = topic_descriptor_without_type_information (
    padded ? &CdrStreamAppendable_padded_wide_desc : &CdrStreamAppendable_wide_desc);
#endif
  rddesc.m_typename = wrdesc.m_typename;
  tp1 = dds_create_topic (dp1, &wrdesc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp1, 0);
  tp2 = dds_create_topic (dp2, &rddesc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (tp2, 0);
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_reliability (qos, DDS_RELIABILITY_RELIABLE, DDS_SECS (5));
  dds_qset_data_representation (qos, 1, &representation);
  rd = dds_create_reader (dp2, tp2, qos, NULL);
  CU_ASSERT_GT_FATAL (rd, 0);
  wr = dds_create_writer (dp1, tp1, qos, NULL);
  CU_ASSERT_GT_FATAL (wr, 0);
  dds_delete_qos (qos);
  sync_reader_writer (dp2, rd, dp1, wr);

  dds_entity_t cond = dds_create_readcondition (rd, DDS_ANY_STATE);
  CU_ASSERT_GT_FATAL (cond, 0);
  dds_entity_t ws = dds_create_waitset (dp2);
  CU_ASSERT_GT_FATAL (ws, 0);
  CU_ASSERT_EQ_FATAL (dds_waitset_attach (ws, cond, 1), DDS_RETCODE_OK);
  const CdrStreamAppendable_narrow sample = { .m1 = 0x12345678 };
  const CdrStreamAppendable_padded_narrow padded_sample = { .m1 = 0x12345678, .m2 = 0x5a };
  CU_ASSERT_EQ_FATAL (dds_write (wr, padded ? (const void *) &padded_sample : (const void *) &sample), DDS_RETCODE_OK);
  dds_attach_t triggered;
  CU_ASSERT_EQ_FATAL (dds_waitset_wait (ws, &triggered, 1, DDS_SECS (5)), 1);

  struct ddsi_serdata *serdata;
  dds_sample_info_t info;
  CU_ASSERT_EQ_FATAL (dds_readcdr (rd, &serdata, 1, &info, DDS_ANY_STATE), 1);
  CU_ASSERT_FATAL (info.valid_data);
  struct dds_serdata_default *data = (struct dds_serdata_default *) serdata;
  CU_ASSERT_EQ_FATAL (ddsrt_fromBE2u (data->hdr.options) & DDS_CDR_HDR_PADDING_MASK, padded ? 3 : 0);
  /* Give any unused capacity a non-default value, independently of allocator
     contents. Leave the payload and its encapsulation padding unchanged. */
  memset (data->data + data->pos, 0x5a, data->size - data->pos);
  ddsi_serdata_unref (serdata);

  CdrStreamAppendable_wide received = { .m1 = -1, .m2 = -1 };
  CdrStreamAppendable_padded_wide padded_received = { .m1 = -1, .m2 = 0xff, .m3 = -1 };
  void *samples[] = { padded ? (void *) &padded_received : (void *) &received };
  CU_ASSERT_EQ_FATAL (dds_take (rd, samples, &info, 1, 1), 1);
  CU_ASSERT_FATAL (info.valid_data);
  if (padded)
  {
    CU_ASSERT_EQ (padded_received.m1, padded_sample.m1);
    CU_ASSERT_EQ (padded_received.m2, padded_sample.m2);
    CU_ASSERT_EQ (padded_received.m3, 0);
  }
  else
  {
    CU_ASSERT_EQ (received.m1, sample.m1);
    CU_ASSERT_EQ (received.m2, 0);
  }
}

#undef D
#undef E
#undef I
#undef K
#undef C
#undef F

CU_Test (ddsc_cdrstream, descriptor_flag_initializer)
{
  /* The first three initializers are pointers. The fourth selects enum defaults. */
  const struct dds_cdrstream_desc_mid_table table = { NULL, NULL, NULL, true, .has_empty_key_external = false };
  CU_ASSERT (table.has_special_defaults != 0);
  CU_ASSERT (table.keyhash_needs_projection == 0);
  CU_ASSERT (table.has_keyholder_layouts == 0);
  CU_ASSERT (table.keyhash_order_unknown == 0);
  CU_ASSERT (table.has_empty_key_external == 0);
}

#define D(n) (&MinXcdrVersion_ ## n ## _desc)
CU_Test (ddsc_cdrstream, supported_data_representations)
{
  enum { XCDR12_REP = DDS_DATA_REPRESENTATION_FLAG_XCDR1 | DDS_DATA_REPRESENTATION_FLAG_XCDR2 };
  static const struct {
    const dds_topic_descriptor_t *desc;
    uint32_t supported_representations;
  } tests[] = {
    { D(t), XCDR12_REP },
    { D(t_nested), XCDR12_REP },
    { D(t_inherit), XCDR12_REP },
    { D(t_opt), XCDR12_REP },
    { D(t_ext), XCDR12_REP },
    { D(t_append), XCDR12_REP },
    { D(t_append_u), XCDR12_REP },
    { D(t_append_nested), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_append_nested_opt), XCDR12_REP },
    { D(t_u_nested_append), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_append_nested_u), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_append_opt), XCDR12_REP },
    { D(t_append_opt_u), XCDR12_REP },
    { D(t_append_seq), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_append_bseq), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_append_arr), DDS_DATA_REPRESENTATION_FLAG_XCDR2 },
    { D(t_mut), XCDR12_REP },
    { D(t_nested_mut), XCDR12_REP },
    { D(t_nested_opt), XCDR12_REP }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test for desc: %s\n", tests[i].desc->m_typename);
    cdrstream_init ();
    CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (tests[i].desc->m_ops), tests[i].supported_representations);

    entity_init (tests[i].desc, DDS_DATA_REPRESENTATION_XCDR1, !(tests[i].supported_representations & DDS_DATA_REPRESENTATION_FLAG_XCDR1));
    entity_init (tests[i].desc, DDS_DATA_REPRESENTATION_XCDR2, false);
    cdrstream_fini ();
  }
}
#undef D


#define D(n) (&CdrStreamOptimize_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_optimize)
{
  static const struct {
    const dds_topic_descriptor_t *desc;
    size_t opt_size_xcdr1;
    size_t opt_size_xcdr2;
    const char *description;
  } tests[] = {
    { D(t1),     4,    4, "final type" },
    { D(t1_a),   0,    0, "appendable type: has DHEADER in CDR" },
    { D(t1_m),   0,    0, "mutable type: has EMHEADER and DHEADERS" },
    { D(t2),    16,    0, "XCDR2 uses 4 byte padding for 64-bits type, does not match memory layout" },
    { D(t3),     0,    0, "external field is pointer type" },
    { D(t4),     5,    5, "nested struct (aligned at 4 byte) at offset 0 can be optimized" },
    { D(t4a),   13,   13, "2 nested structs, alignment in CDR equal to memory alignment" },
    { D(t4b),   29,   29, "2 levels of nesting, also using same alignment in CDR and memory" },
    { D(t5),    16,    0, "XCDR2 uses 4 byte alignment for 64 bits types" },
    { D(t5a),    0,    0, "array of non-primitive type is currently not optimized (FIXME: could be optimized for XCDR1?)" },
    { D(t6),    16,   16, "CDR and memory have equal alignment" },
    { D(t6a),    0,    0, "CDR and memory have equal alignment but boolean prevents optimization" },
    { D(t7),     0,    0, "field f2 is 1-byte aligned in CDR (because of 1-byte type in nested type), but 2-byte in memory" },
    { D(t8),     0,    0, "type of f2 is appendable" },
    { D(t9),     3,    0, "bitmask (bit bound 8) array (dheader in v2)" },
    { D(t10),   12,    0, "enum (bit bound 32) array (dheader in v2)" },
    { D(t11),  410,  410, "final type with array" },
    { D(t11a),   0,    0, "final type with array but boolean prevents optimization" },
    { D(t12),    4,    4, "32 bits bitmask" },
    { D(t13),    1,    1, "8 bit bitmask" },
    { D(t14),    8,    8, "64 bits bitmask" },
    { D(t15),  100,  100, "2 levels of nesting with array in inner type" },
    { D(t16),    0,    0, "string member is ptr" },
    { D(t17),    0,    0, "string array is array of ptrs" },
    { D(t18),    0,    0, "sequence has ptr" },
    { D(t19),    0,    0, "external member is ptr" },
    { D(t20),    0,    0, "external array is ptr" },
    { D(t21),    0,    0, "8 bit enum maps to 32 bits enum in memory" },
    { D(t22),    0,    0, "16 bits enum maps to 32 bits enum in memory" },
    { D(t23),    0,    0, "external nested struct is ptr" },
    { D(t24),    0,    0, "external memner in nested struct" },
    { D(t25),    0,    0, "union type currently not optimized" },
    { D(t26),    0,    0, "union type member currently not optimized" },
    { D(t27),   16,    0, "inheritance, base members before derived type members, xcdr2 has 4 byte alignment for long long" },
    { D(t28),    0,    0, "array of booleans" },
    { D(t29),    0,    0, "boolean in extended struct" },
    { D(t30),    0,    0, "boolean in base struct" }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test for desc %s: %s ", tests[i].desc->m_typename, tests[i].description);
    struct dds_cdrstream_desc ddsi_desc = { .ops.nops = tests[i].desc->m_nops, .ops.ops = (uint32_t *) tests[i].desc->m_ops, .size = tests[i].desc->m_size };
    size_t opt1 = dds_stream_check_optimize (&ddsi_desc, XCDR1);
    size_t opt2 = dds_stream_check_optimize (&ddsi_desc, XCDR2);
    printf ("(opt cdr1: %zu, cdr2: %zu)\n", opt1, opt2);
    fflush (stdout);
    CU_ASSERT_EQ_FATAL (opt1, tests[i].opt_size_xcdr1);
    CU_ASSERT_EQ_FATAL (opt2, tests[i].opt_size_xcdr2);
  }
}
#undef D


#define D(n) (&CdrStreamDataTypeInfo_ ## n ## _desc)
CU_Test (ddsc_cdrstream, data_type_info)
{
  static const struct {
    const dds_topic_descriptor_t *desc;
    uint64_t data_types;
  } tests[] = {
    { D(dti_struct),   DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_string),   0 },
    { D(dti_bstring),  DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_seq),      0 },
    { D(dti_bseq),     0 },
    { D(dti_seq_str),  0 },
    { D(dti_arr),      DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_arr_bstr), DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_opt),      DDS_DATA_TYPE_DEFAULTS_TO_XCDR2 },
    { D(dti_ext),      0 },
    { D(dti_struct_key),          DDS_DATA_TYPE_CONTAINS_KEY | DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_struct_nested_key),   DDS_DATA_TYPE_CONTAINS_KEY | DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_struct_nested_nokey), DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_union),    DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_union_string),  0 },
    { D(dti_union_enum),    DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_union_seq),     0 },
    { D(dti_union_arr),     DDS_DATA_TYPE_IS_MEMCPY_SAFE },
    { D(dti_union_struct),  DDS_DATA_TYPE_IS_MEMCPY_SAFE }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test for desc %s ", tests[i].desc->m_typename);
    uint64_t data_types = dds_stream_data_types (tests[i].desc->m_ops);
    printf ("(data types actual %"PRIu64", expected %"PRIu64")\n", data_types, tests[i].data_types);
    fflush (stdout);
    CU_ASSERT_EQ_FATAL (data_types, tests[i].data_types);
  }
}
#undef D



// Skip-default tests
typedef void sample_init_fn (uint8_t *data);
typedef void default_check_fn (uint8_t *data);

static void init_sub1 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t1_sub *t1 = (struct CdrStreamSkipDefault_t1_sub *) data;
  t1->f2.s2 = NULL;
  t1->f2.s3 = (dds_sequence_string) { ._length = 1, ._maximum = 1, ._release = true, ._buffer = ddsrt_malloc (1 * sizeof (*t1->f2.s3._buffer)) };
  t1->f2.s3._buffer[0] = ddsrt_strdup ("test");
}

static void check_t1 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t1_sub *t1 = (struct CdrStreamSkipDefault_t1_sub *) data;
  CU_ASSERT_EQ_FATAL (t1->f2.s1, 0);
  CU_ASSERT_EQ_FATAL (strlen (t1->f2.s2), 0);
  CU_ASSERT_EQ_FATAL (t1->f2.s3._length, 0);
  CU_ASSERT_EQ_FATAL (t1->f2.s3._maximum, 1);
  CU_ASSERT_EQ_FATAL (t1->f2.s3._release, true);
  CU_ASSERT_NEQ_FATAL (t1->f2.s3._buffer, NULL);
}

static void init_sub2 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t2_sub *t2 = (struct CdrStreamSkipDefault_t2_sub *) data;
  t2->f2.s2 = ddsrt_strdup ("test");
  t2->f2.s4 = NULL;
}

static void check_t2 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t2_sub *t2 = (struct CdrStreamSkipDefault_t2_sub *) data;
  CU_ASSERT_EQ_FATAL (t2->f2.s1, 0);
  CU_ASSERT_EQ_FATAL (strlen (t2->f2.s2), 0);
  CU_ASSERT_EQ_FATAL (t2->f2.s3, 0);
  CU_ASSERT_NEQ_FATAL (t2->f2.s4, NULL);
  CU_ASSERT_EQ_FATAL (*t2->f2.s4, 0);
  CU_ASSERT_EQ_FATAL (t2->f3, 0.0);
}

static void init_sub3 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t3_sub *t3 = (struct CdrStreamSkipDefault_t3_sub *) data;
  t3->f2.s2.s1 = NULL;
  t3->f2.s2.s2 = (dds_sequence_long) { ._length = 0, ._maximum = 0, ._release = false };
  t3->f4.s1 = NULL;
  t3->f4.s2 = (dds_sequence_long) { ._length = 2, ._maximum = 2, ._release = true, ._buffer = ddsrt_malloc (2 * sizeof (*t3->f4.s2._buffer)) };
}

static void check_t3 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t3_sub *t3 = (struct CdrStreamSkipDefault_t3_sub *) data;
  CU_ASSERT_EQ_FATAL (t3->f2.s1, 0);
  CU_ASSERT_EQ_FATAL (strlen (t3->f2.s2.s1), 0);
  CU_ASSERT_EQ_FATAL (t3->f2.s2.s2._length, 0);
  CU_ASSERT_EQ_FATAL (t3->f2.s2.s2._maximum, 0);
  CU_ASSERT_EQ_FATAL (t3->f3, 0);
  CU_ASSERT_EQ_FATAL (strlen (t3->f4.s1), 0);
  CU_ASSERT_EQ_FATAL (t3->f4.s2._length, 0);
  CU_ASSERT_EQ_FATAL (t3->f4.s2._maximum, 2);
  CU_ASSERT_EQ_FATAL (t3->f4.s2._release, true);
  CU_ASSERT_NEQ_FATAL (t3->f4.s2._buffer, NULL);
}

static void init_sub4 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t4_sub *t4 = (struct CdrStreamSkipDefault_t4_sub *) data;
  t4->f2.s2.s2 = ddsrt_malloc (sizeof (*t4->f2.s2.s2));
  (*t4->f2.s2.s2) = (dds_sequence_long) { ._length = 3, ._maximum = 3, ._release = true, ._buffer = ddsrt_malloc (3 * sizeof (*t4->f2.s2.s2->_buffer)) };
  t4->f4.s2 = ddsrt_malloc (sizeof (*t4->f2.s2.s2));
  (*t4->f4.s2) = (dds_sequence_long) { ._length = 1, ._maximum = 4, ._release = true, ._buffer = ddsrt_malloc (4 * sizeof (*t4->f4.s2->_buffer)) };
}

static void check_t4 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t4_sub *t4 = (struct CdrStreamSkipDefault_t4_sub *) data;
  CU_ASSERT_EQ_FATAL (t4->f2.s1, 0);
  CU_ASSERT_EQ_FATAL (t4->f2.s2.s1, 0);
  CU_ASSERT_NEQ_FATAL (t4->f2.s2.s2, NULL);
  CU_ASSERT_EQ_FATAL (t4->f2.s2.s2->_length, 0); // only length is reset, buffer and max are retained
  CU_ASSERT_EQ_FATAL (t4->f4.s1, 0);
  CU_ASSERT_NEQ_FATAL (t4->f4.s2, NULL);
  CU_ASSERT_EQ_FATAL (t4->f4.s2->_length, 0);
}


static void init_sub5 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t5_sub *t5 = (struct CdrStreamSkipDefault_t5_sub *) data;
  t5->f2.s2.s2 = (dds_sequence_long) { ._release = false, ._length = 0, ._maximum = 0 };
}

static void check_t5 (uint8_t *data)
{
  struct CdrStreamSkipDefault_t5_sub *t5 = (struct CdrStreamSkipDefault_t5_sub *) data;
  CU_ASSERT_EQ_FATAL (t5->f2.s2.s1, 0);
  CU_ASSERT_EQ_FATAL (t5->f2.s2.s2._length, 0);
  CU_ASSERT_EQ_FATAL (t5->f2.s2.s2._maximum, 0);
}

#define D(n) (&CdrStreamSkipDefault_ ## n ## _desc)
CU_Test (ddsc_cdrstream, skip_default)
{
  static const struct {
    const dds_topic_descriptor_t *desc_pub;
    const dds_topic_descriptor_t *desc_sub;
    sample_init_fn *init_sub;
    default_check_fn *check_sub;
    const char *description;
    bool test_xcdr1;
  } tests[] = {
    { D(t1_pub), D(t1_sub), init_sub1, check_t1, "appendable top-level, appendable member", false },
    { D(t2_pub), D(t2_sub), init_sub2, check_t2, "appendable top-level, mutable member", true },
    { D(t3_pub), D(t3_sub), init_sub3, check_t3, "mutable top-level, nested mutable member", true },
    { D(t4_pub), D(t4_sub), init_sub4, check_t4, "mutable top-level, nested appendable member", false },
    { D(t5_pub), D(t5_sub), init_sub5, check_t5, "top-level equal, mutable member different", true }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    for (uint32_t x = 0; x <= (tests[i].test_xcdr1 ? 1u : 0u); x++)
    {
      tprintf("running test for desc %s/%s, XCDR%u: %s\n", tests[i].desc_pub->m_typename, tests[i].desc_sub->m_typename, x ? 1 : 2, tests[i].description);

      struct dds_cdrstream_desc desc_pub, desc_sub;
      dds_cdrstream_desc_from_topic_desc (&desc_pub, tests[i].desc_pub);
      assert (desc_pub.ops.ops);
      dds_cdrstream_desc_from_topic_desc (&desc_sub, tests[i].desc_sub);
      assert (desc_sub.ops.ops);

      dds_ostream_t os = { .m_xcdr_version = x ? DDSI_RTPS_CDR_ENC_VERSION_1 : DDSI_RTPS_CDR_ENC_VERSION_2 };
      uint8_t *sample_pub = ddsrt_malloc (desc_pub.size);
      memset (sample_pub, 0xef, desc_pub.size); // assumes no pointers (strings, sequences, @external, @optional) in pub type
      bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, sample_pub, &desc_pub);
      CU_ASSERT_FATAL (ret);

      uint8_t *sample_sub = ddsrt_malloc (desc_sub.size);
      memset (sample_sub, 0xbe, desc_sub.size);
      tests[i].init_sub (sample_sub);
      dds_istream_t is = { .m_buffer = os.m_buffer, .m_index = 0, .m_size = os.m_index, .m_xcdr_version = os.m_xcdr_version };
      dds_stream_read_sample (&is, sample_sub, &dds_cdrstream_default_allocator, &desc_sub);
      tests[i].check_sub (sample_sub);

      // clean-up
      dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
      ddsrt_free (sample_pub);
      dds_stream_free_sample (sample_sub, &dds_cdrstream_default_allocator, desc_sub.ops.ops);
      ddsrt_free (sample_sub);

      dds_cdrstream_desc_fini (&desc_pub, &dds_cdrstream_default_allocator);
      dds_cdrstream_desc_fini (&desc_sub, &dds_cdrstream_default_allocator);
    }
  }
}
#undef D

CU_Test (ddsc_cdrstream, bounded_wstring_reuse)
{
  // Reading a short bounded wstring into storage that holds a longer value must
  // terminate the string right after the new characters, on every wchar_t size.
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamWstring_t2_desc), DDS_RETCODE_OK);
  for (uint32_t version = XCDR1; version <= XCDR2; version++)
  {
    CdrStreamWstring_t2 sample_rd = { .ws1 = L"x", .ws2 = L"xy", .k = 0 };
    static const wchar_t *values[] = { L"ab", L"a", L"" };
    for (size_t i = 0; i < sizeof (values) / sizeof (values[0]); i++)
    {
      CdrStreamWstring_t2 sample = { .k = 1 };
      wcscpy (sample.ws1, values[i][0] ? L"b" : L"");
      wcscpy (sample.ws2, values[i]);
      dds_ostream_t os;
      dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, version);
      CU_ASSERT_FATAL (dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc));
      uint32_t actual_size = 0;
      CU_ASSERT_EQ_FATAL (dds_stream_normalize (os.m_buffer, os.m_index, false, version, &desc, false, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
      dds_istream_t is;
      dds_istream_init_well_formed (&is, actual_size, os.m_buffer, version);
      dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT_EQ_FATAL (wcscmp (sample_rd.ws1, sample.ws1), 0);
      CU_ASSERT_EQ_FATAL (wcscmp (sample_rd.ws2, sample.ws2), 0);
      dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
    }
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, wide_default_storage)
{
  struct dds_cdrstream_desc desc, desc_short;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamSkipDefault_wide_defaults_desc), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc_short, &CdrStreamSkipDefault_t3_pub_desc), DDS_RETCODE_OK);

  wchar_t ext_chars[3] = { L'x', L'y', L'z' };
  wchar_t text[2] = L"a";
  wchar_t texts[2][2] = { L"b", L"c" };
  CdrStreamSkipDefault_wide_defaults sample = {
    .f1 = 42, .chars = { L'd', L'e', L'f' }, .ext_chars = &ext_chars,
    .text = &text, .texts = &texts
  };
  const CdrStreamSkipDefault_t3_pub sample_short = { .f1 = 42 };

  for (uint32_t version = XCDR1; version <= XCDR2; version++)
  {
    CdrStreamSkipDefault_wide_defaults sample_rd = { 0 };
    // Defaulting must clear every wchar_t, including storage past the CDR width.
    for (uint32_t i = 0; i < 3; i++)
      sample_rd.chars[i] = L'!';

    // Default fresh storage, read both union cases, then default populated storage.
    for (uint32_t pass = 0; pass < 4; pass++)
    {
      const bool defaults = (pass == 0 || pass == 3);
      sample.choice._d = (pass == 2) ? 1 : 0;
      if (sample.choice._d == 0)
        sample.choice._u.text = &text;
      else
        sample.choice._u.texts = &texts;

      dds_ostream_t os;
      dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, version);
      CU_ASSERT_FATAL (dds_stream_write_sample (&os, &dds_cdrstream_default_allocator,
        defaults ? (const void *) &sample_short : (const void *) &sample, defaults ? &desc_short : &desc));
      uint32_t actual_size = 0;
      CU_ASSERT_EQ_FATAL (dds_stream_normalize (os.m_buffer, os.m_index, false, version, &desc, false, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
      CU_ASSERT_EQ_FATAL (actual_size, os.m_index);
      dds_istream_t is;
      dds_istream_init_well_formed (&is, actual_size, os.m_buffer, version);
      dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT_EQ_FATAL (is.m_index, actual_size);

      CU_ASSERT_EQ_FATAL (sample_rd.f1, 42);
      CU_ASSERT_NEQ_FATAL (sample_rd.ext_chars, NULL);
      CU_ASSERT_NEQ_FATAL (sample_rd.text, NULL);
      CU_ASSERT_NEQ_FATAL (sample_rd.texts, NULL);
      for (uint32_t i = 0; i < 3; i++)
      {
        CU_ASSERT_EQ_FATAL (sample_rd.chars[i], defaults ? L'\0' : sample.chars[i]);
        CU_ASSERT_EQ_FATAL ((*sample_rd.ext_chars)[i], defaults ? L'\0' : ext_chars[i]);
      }
      CU_ASSERT_EQ_FATAL (wcscmp (*sample_rd.text, defaults ? L"" : text), 0);
      for (uint32_t i = 0; i < 2; i++)
        CU_ASSERT_EQ_FATAL (wcscmp ((*sample_rd.texts)[i], defaults ? L"" : texts[i]), 0);

      CU_ASSERT_EQ_FATAL (sample_rd.choice._d, defaults ? 0 : sample.choice._d);
      if (sample_rd.choice._d == 0)
      {
        CU_ASSERT_NEQ_FATAL (sample_rd.choice._u.text, NULL);
        CU_ASSERT_EQ_FATAL (wcscmp (*sample_rd.choice._u.text, defaults ? L"" : text), 0);
      }
      else
      {
        CU_ASSERT_NEQ_FATAL (sample_rd.choice._u.texts, NULL);
        for (uint32_t i = 0; i < 2; i++)
          CU_ASSERT_EQ_FATAL (wcscmp ((*sample_rd.choice._u.texts)[i], texts[i]), 0);
      }
      dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
    }
    dds_stream_free_sample (&sample_rd, &dds_cdrstream_default_allocator, desc.ops.ops);
  }
  dds_cdrstream_desc_fini (&desc_short, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

#define VAR (DDS_FIXED_KEY_MAX_SIZE + 1)
#define D(n) (&CdrStreamKeySize_ ## n ## _desc)
CU_Test(ddsc_cdrstream, key_size)
{
  static const struct {
    const dds_topic_descriptor_t *desc;
    bool fixed_key_xcdr1;
    bool fixed_key_xcdr2;
    uint32_t keysz_xcdr1;
    uint32_t keysz_xcdr2;
    bool fixed_key_xcdrv2_keyhash;
  } tests[] = {
    { D(t1), true, true, 6, 6, true },   // key size: 4 + 2
    { D(t2), false, true, VAR, 14, true },  // key size: 1 + 7/3 (pad) + 8 + 2
    { D(t3), false, true, VAR, 14, true },  // key size: 1 + 7/3 (pad) + 8 + 2
    { D(t4), false, true, VAR, 13, true },  // key size: 1 + 1 (pad) + 2 + 4/0 (pad) + 8 + 1
    { D(t5), false, false, VAR, VAR, false },
    { D(t6), true, true, 16, 16, true }, // key size: 8 + 1 + 3 (pad) + 4
    { D(t7), false, true, VAR, 16, true }, // key size: 2 + 6/2 (pad) + 8 + 1 + 1 (pad) 2
    { D(t8), true, true, 15, 15, true },
    { D(t9), true, true, 12, 12, true },
    { D(t10), true, true, 8, 8, true }, // key size: 8
    { D(t11), true, true, 16, 16, true }, // key size: 8 + 8
    { D(t12), true, true, 16, 16, true }, // key size: 1 + 3 (pad) + 8 + 4
    { D(t13), true, true, 16, 16, true }, // key size XCDR1: 4 + 1 + 3 (pad) + 8 / XCDR2: 8 + 1 + 3 (pad) + 4
    { D(t14), false, true, VAR, 16, true }, // key size XCDR1: 1 + 7 (pad) + 8 + 4 / XCDR2: 1 + 3 (pad) + 8 + 4
    { D(t15), true, true, 12, 12, false }, // key size XCDR1: 1 + 1 + 1 + 1 (pad) + 4 + 4 / XCDR2: 1 + 1 + 1 + 1 (pad) + 4 + 4 / XCDR2_KH: 1 + 3 (pad) + 4 + 1 + 3 (pad) + 4 + 1
    { D(t16), true, true, 4, 4, true }, // key size: 4
    { D(t17), true, true, 1, 1, true }, // key size: 1
    { D(t18), true, true, 10, 16, true }, // key size XCDR1: 1 + 1 (pad) + 4 * 2 / XCDR2: 1 + 3 (pad) + 4 (dheader) + 4 * 2
    { D(t19), true, true, 4, 4, true }, // key size: 4
    { D(t20), true, true, 1, 1, true }, // key size: 1
    { D(t21), true, true, 16, 16, true }, // key size XCDR1: 1 + 7 (pad) + 1 * 8 / XCDR2: 1 + 3 (pad) + 4 (dheader) + 1 * 8 /

    { D(t22), true, true, 4, 8, true }, // key size: XCDR1: 4 / XCDR2: 4 (dh) + 4
    { D(t23), false, true, VAR, 12, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4
    { D(t24), false, true, 0, 12, true }, // key size: XCDR2: 4 (dh) + 4 (dh) + 4
    { D(t25), false, false, VAR, VAR, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4 (dh) + 4 (emh) + 4
    { D(t26), false, false, 0, VAR, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4 (emh-nextint) + 4 (dh) + 1
    { D(t27), false, true, 0, 9, true }, // key size: XCDR2: 4 (dh) + 4 (dh) + 1
    { D(t28), false, true, VAR, 14, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4 (dh) + 2 * 1
    { D(t29), false, true, VAR, 12, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4

    { D(t30), false, false, VAR, VAR, false },
    { D(t31), true, true, 16, 16, true }, // key size: 4 (length) + 3 * 4
    { D(t32), true, true, 11, 11, true }, // key size: 1 + 3 (pad) + 4 (length) + 3 * 1
    { D(t33), true, true, 6, 10, true }, // key size: XCDR1: 4 (length) + 2 * 1 / XCDR2: 4 (dh) + 4 (length) + 2 * 1
    { D(t34), false, false, VAR, VAR, false },
    { D(t35), false, true, 0, 13, true }, // key size: XCDR2: 4 (dh) + 4 (length) + 4 (dh) + 1
    { D(t36), true, true, 16, 16, true }, // key size: 4 (length) + 12 * 1
    { D(t37), false, true, VAR, 16, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4 (length) + 4
    { D(t38), true, true, 12, 16, true }, // key size: XCDR1: 4 (length) + 2 * (1 + 1 (pad) + 2) / XCDR2: 4 (dh) + 4 (length) + 2 * (1 + 1 (pad) + 2)

    { D(t39), true, true, 2, 6, true }, // key size: XCDR1: 2 * 1 / XCDR2: 4 (dh) + 2 * 1
    { D(t40), true, true, 4, 8, true }, // key size: XCDR1: 4 * 1 / XCDR2: 4 (dh) + 4 * 1
    { D(t41), false, true, 0, 9, true }, // key size: XCDR2: 4 (dh) + 4 (dh) + 1
    { D(t42), false, true, VAR, 16, true }, // key size: XCDR2: 4 (dh) + 4 (emh) + 4 (dh) + 4
    { D(t43), true, true, 8, 12, true }, // key size: XCDR1: 2 * (1 + 1 (pad) + 2) / XCDR2: 4 (dh) + 2 * (1 + 1 (pad) + 2)

    { D(t44), false, false, VAR, VAR, false },
    { D(t45), false, false, VAR, VAR, false },
    { D(t46), false, false, VAR, VAR, false },
    { D(seq_size_17), false, false, VAR, VAR, false }, // 4 + 13, one byte larger than t36
    { D(seq_size_add_overflow), false, false, VAR, VAR, false }, // 4 + (2^32 - 4)
    { D(seq_size_mul_overflow), false, false, VAR, VAR, false }, // 4 + 4 * 2^30

    { D(empty_key_array), true, true, 0, 4, true }, // XCDR2 DHEADER only
    { D(empty_key_bseq), true, true, 4, 8, true }, // sequence length plus XCDR2 DHEADER
    { D(empty_key_seq), true, true, 4, 8, true },

    { D(t47), true, true, 4, 4, true },
    { D(t48), true, true, 5, 5, true },
    { D(shared_union_key_offsets), true, true, 13, 13, true },
  };

  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++) {
    tprintf ("running test for type: %s\n", tests[i].desc->m_typename);

    uint32_t keysz_xcdrv1 = 0, keysz_xcdrv2 = 0;
    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    uint32_t key_flags = dds_stream_descriptor_flags (&desc, tests[i].desc->m_flagset, &keysz_xcdrv1,
        &keysz_xcdrv2);
    CU_ASSERT_EQ_FATAL (key_flags, desc.flagset);
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_FIXED_KEY) != 0, tests[i].fixed_key_xcdr1);
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_FIXED_KEY_XCDR2) != 0, tests[i].fixed_key_xcdr2);
    CU_ASSERT_EQ_FATAL (keysz_xcdrv1, tests[i].keysz_xcdr1);
    CU_ASSERT_EQ_FATAL (keysz_xcdrv2, tests[i].keysz_xcdr2);
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_FIXED_KEY_XCDR2_KEYHASH) != 0, tests[i].fixed_key_xcdrv2_keyhash);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef VAR
#undef D

CU_Test(ddsc_cdrstream, keyhash_output_version)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  const CdrStreamKeySize_t14 sample = { .b = 'x', .a = 1.0, .c = 2.0f };
  const unsigned char expected[] = { 'x', 0, 0, 0, SER64BE(UINT64_C(0x3ff0000000000000)), SER32BE(0x40000000) };
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeySize_t14_desc), DDS_RETCODE_OK);
  dds_ostream_t key;
  dds_ostream_init (&key, a, 0, XCDR1);
  CU_ASSERT_FATAL (dds_stream_write_key (&key, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, (const char *) &sample, &desc));
  CU_ASSERT_EQ (key.m_index, 20); /* XCDR1 aligns the double to eight bytes. */

  dds_ostreamBE_t hash;
  dds_ostreamBE_init (&hash, a, 0, XCDR1);
  CU_ASSERT_FATAL (dds_stream_write_keyBE (&hash, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, (const char *) &sample, &desc));
  CU_ASSERT_MEMEQ (hash.x.m_buffer, hash.x.m_index, expected, sizeof (expected));
  CU_ASSERT_EQ (hash.x.m_xcdr_version, XCDR1);

  hash.x.m_index = 0;
  dds_istream_t is;
  dds_istream_init_well_formed (&is, key.m_index, key.m_buffer, XCDR1);
  dds_stream_extract_keyBE_from_key (&is, &hash, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, &desc);
  CU_ASSERT_MEMEQ (hash.x.m_buffer, hash.x.m_index, expected, sizeof (expected));
  CU_ASSERT_EQ (hash.x.m_xcdr_version, XCDR1);
  CU_ASSERT_EQ (is.m_index, key.m_index);
  CU_ASSERT_EQ (is.m_xcdr_version, XCDR1);
  dds_ostreamBE_fini (&hash, a);
  dds_ostream_fini (&key, a);
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test(ddsc_cdrstream, standalone_key_descriptor)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  const CdrStreamKeyFlags_ordered sample = { .elements = {{ .first = 1, .second = 2 }}, .tag = 3, .payload = 4 };
  const uint8_t key_cdr[] = { SER32(2), 1, 2, 3 };
  const uint8_t keyhash[DDS_FIXED_KEY_MAX_SIZE] = { 3, 0, 0, 0, 0, 0, 0, 2, 2, 1 };

  struct dds_cdrstream_desc initialized;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&initialized, &CdrStreamKeyFlags_ordered_desc), DDS_RETCODE_OK);
  const struct dds_cdrstream_desc *descs[] = { &initialized, &CdrStreamKeyFlags_ordered_cdrstream_desc };
  for (size_t i = 0; i < sizeof (descs) / sizeof (descs[0]); i++)
  {
    const struct dds_cdrstream_desc *desc = descs[i];
    dds_ostream_t data, key, extracted;
    dds_ostream_init (&data, a, 0, XCDR2);
    dds_ostream_init (&key, a, 0, XCDR2);
    dds_ostream_init (&extracted, a, 0, XCDR2);
    CU_ASSERT_FATAL (dds_stream_write_sample (&data, a, &sample, desc));
    CU_ASSERT_EQ_FATAL (dds_stream_getsize_key ((const char *) &sample, desc, XCDR2), sizeof (key_cdr));
    CU_ASSERT_FATAL (dds_stream_write_key (&key, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, (const char *) &sample, desc));
    CU_ASSERT_MEMEQ_FATAL (key.m_buffer, key.m_index, key_cdr, sizeof (key_cdr));
    dds_istream_t is;
    dds_istream_init_well_formed (&is, data.m_index, data.m_buffer, XCDR2);
    CU_ASSERT_FATAL (dds_stream_extract_key_from_data (&is, &extracted, a, desc));
    CU_ASSERT_MEMEQ_FATAL (extracted.m_buffer, extracted.m_index, key_cdr, sizeof (key_cdr));
    uint32_t actual_size;
    CU_ASSERT_EQ_FATAL (dds_stream_normalize (key.m_buffer, key.m_index, false, XCDR2, desc, true, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ_FATAL (actual_size, key.m_index);

    dds_ostreamBE_t hash;
    dds_ostreamBE_init (&hash, a, 0, XCDR1);
    CU_ASSERT_FATAL (dds_stream_write_keyBE (&hash, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, (const char *) &sample, desc));
    CU_ASSERT_MEMEQ_FATAL (hash.x.m_buffer, hash.x.m_index, keyhash, 10);
    hash.x.m_index = 0;
    dds_istream_init_well_formed (&is, key.m_index, key.m_buffer, XCDR2);
    dds_stream_extract_keyBE_from_key (&is, &hash, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, desc);
    CU_ASSERT_MEMEQ_FATAL (hash.x.m_buffer, hash.x.m_index, keyhash, 10);

    CdrStreamKeyFlags_ordered result = {0};
    dds_istream_init_well_formed (&is, key.m_index, key.m_buffer, XCDR2);
    dds_stream_read_key (&is, (char *) &result, a, desc);
    CU_ASSERT_EQ (result.elements[0].first, sample.elements[0].first);
    CU_ASSERT_EQ (result.elements[0].second, sample.elements[0].second);
    CU_ASSERT_EQ (result.tag, sample.tag);
    CU_ASSERT_EQ (result.payload, 0);
    memset (&result, 0, sizeof (result));
    CU_ASSERT_FATAL (dds_stream_read_keyhash (keyhash, &result, a, desc, DDS_STREAM_NORMALIZE_FLAG_NONE));
    CU_ASSERT_EQ (result.elements[0].first, sample.elements[0].first);
    CU_ASSERT_EQ (result.elements[0].second, sample.elements[0].second);
    CU_ASSERT_EQ (result.tag, sample.tag);
    CU_ASSERT_EQ (result.payload, 0);
    dds_ostreamBE_fini (&hash, a);
    dds_ostream_fini (&extracted, a);
    dds_ostream_fini (&key, a);
    dds_ostream_fini (&data, a);
  }
  dds_cdrstream_desc_fini (&initialized, a);
}

static void write_empty_sequence_keyhash (unsigned char hash[DDS_FIXED_KEY_MAX_SIZE], const void *src, const struct dds_cdrstream_desc *desc)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  dds_ostreamBE_t os;
  dds_ostreamBE_init (&os, a, 0, XCDR2);
  CU_ASSERT_FATAL (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, src, desc));
  CU_ASSERT_EQ_FATAL (os.x.m_index, 8);
  memcpy (hash, os.x.m_buffer, os.x.m_index);
  dds_ostreamBE_fini (&os, a);
}

CU_Test(ddsc_cdrstream, direct_keyhash_empty_sequence_budget)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeySize_empty_key_seq_desc), DDS_RETCODE_OK);
  const uint32_t limit = 65536 / sizeof (CdrStreamKeySize_empty_key_element);
  for (uint32_t n = limit; n <= limit + 1; n++)
  {
    CdrStreamKeySize_empty_key_seq src = { .elements = {
      ._length = n, ._maximum = n, ._buffer = ddsrt_calloc (n, sizeof (*src.elements._buffer)) } };
    unsigned char hash[DDS_FIXED_KEY_MAX_SIZE] = { 0 };
    write_empty_sequence_keyhash (hash, &src, &desc);
    ddsrt_free (src.elements._buffer);

    CdrStreamKeySize_empty_key_seq dst = { 0 };
    CU_ASSERT_EQ (dds_stream_read_keyhash (hash, &dst, a, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE), n == limit);
    CU_ASSERT_EQ (dst.elements._maximum, n == limit ? n : 0);
    dds_stream_free_sample (&dst, a, desc.ops.ops);
  }
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test(ddsc_cdrstream, direct_keyhash_empty_external_sequence_budget)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeySize_empty_external_seq_desc), DDS_RETCODE_OK);
  CdrStreamKeySize_empty_external_leaf leaf = { .payload = { 1 } };
  CdrStreamKeySize_empty_external_middle middle = { .leaf = &leaf };
  const uint32_t limit = 65536 / (sizeof (CdrStreamKeySize_empty_external_element) + sizeof (middle) + sizeof (leaf));
  for (uint32_t n = limit; n <= limit + 1; n++)
  {
    CdrStreamKeySize_empty_external_seq src = { .elements = {
      ._length = n, ._maximum = n, ._buffer = ddsrt_malloc (n * sizeof (*src.elements._buffer)) } };
    for (uint32_t i = 0; i < n; i++)
      src.elements._buffer[i].middle = &middle;
    unsigned char hash[DDS_FIXED_KEY_MAX_SIZE] = { 0 };
    write_empty_sequence_keyhash (hash, &src, &desc);
    ddsrt_free (src.elements._buffer);

    CdrStreamKeySize_empty_external_seq dst = { 0 };
    CU_ASSERT_EQ_FATAL (dds_stream_read_keyhash (hash, &dst, a, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE), n == limit);
    CU_ASSERT_EQ_FATAL (dst.elements._length, n == limit ? n : 0);
    for (uint32_t i = 0; i < dst.elements._length; i++)
    {
      CU_ASSERT_FATAL (dst.elements._buffer[i].middle != NULL);
      CU_ASSERT_FATAL (dst.elements._buffer[i].middle->leaf != NULL);
      CU_ASSERT_EQ (dst.elements._buffer[i].middle->leaf->payload[0], 0);
    }
    dds_stream_free_sample (&dst, a, desc.ops.ops);
  }
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test(ddsc_cdrstream, desc_init_rejects_invalid_ops)
{
  /* A malformed descriptor must fail initialization rather than abort or spin. */
  static const uint32_t unknown_opcode[] = { 0xfe000000u, DDS_OP_RTS };
  static const uint32_t toplevel_stu[] = { DDS_OP_ADR | DDS_OP_TYPE_STU, 0, DDS_OP_RTS };
  static const uint32_t kof_member[] = { DDS_OP_KOF | 1, 0, DDS_OP_RTS };
  static const uint32_t seq_of_ext[] = {
    DDS_OP_ADR | DDS_OP_TYPE_SEQ | (DDS_OP_VAL_EXT << 8), 0, 0, (4u << 16) + 5u,
    DDS_OP_RTS, DDS_OP_RTS
  };
  static const uint32_t plc_without_plm[] = { DDS_OP_PLC, DDS_OP_ADR | DDS_OP_TYPE_4BY, 0, DDS_OP_RTS };
  static const struct { const char *name; const uint32_t *ops; uint32_t nops; } tests[] = {
    { "unknown opcode", unknown_opcode, sizeof (unknown_opcode) / sizeof (unknown_opcode[0]) },
    { "top-level STU", toplevel_stu, sizeof (toplevel_stu) / sizeof (toplevel_stu[0]) },
    { "KOF member", kof_member, sizeof (kof_member) / sizeof (kof_member[0]) },
    { "sequence of EXT", seq_of_ext, sizeof (seq_of_ext) / sizeof (seq_of_ext[0]) },
    { "PLC without PLM", plc_without_plm, sizeof (plc_without_plm) / sizeof (plc_without_plm[0]) }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    printf ("desc_init_rejects_invalid_ops: %s\n", tests[i].name);
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ (dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (uint32_t), dds_alignof (uint32_t), 0,
      tests[i].ops, tests[i].nops, NULL, 0), DDS_RETCODE_BAD_PARAMETER);
    CU_ASSERT (desc.ops.ops == NULL);
  }

  enum dds_cdr_type_extensibility ext;
  CU_ASSERT (!dds_stream_extensibility (unknown_opcode, &ext));
  CU_ASSERT (!dds_stream_extensibility (kof_member, &ext));
}

CU_Test(ddsc_cdrstream, standalone_key_ops_report_invalid_desc)
{
  /* A standalone descriptor derives its key metadata per call. If that
     fails, reading or converting a key must report it to the caller. */
  static const uint32_t ops[] = { 0xfe000000u, DDS_OP_RTS };
  const struct dds_cdrstream_desc desc = {
    .size = sizeof (uint32_t), .align = dds_alignof (uint32_t),
    .ops = { .nops = sizeof (ops) / sizeof (ops[0]), .ops = (uint32_t *) ops }
  };
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  unsigned char buf[4] = { 0 };
  uint32_t sample = 0;

  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (buf), buf, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT (!dds_stream_read_key (&is, (char *) &sample, a, &desc));

  dds_istream_init_well_formed (&is, sizeof (buf), buf, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostream_t os;
  dds_ostream_init (&os, a, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT (!dds_stream_extract_key_from_key (&is, &os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, &desc));
  CU_ASSERT_EQ (os.m_index, 0);
  dds_ostream_fini (&os, a);

  dds_istream_init_well_formed (&is, sizeof (buf), buf, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostreamBE_t osbe;
  dds_ostreamBE_init (&osbe, a, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  CU_ASSERT (!dds_stream_extract_keyBE_from_key (&is, &osbe, DDS_CDR_KEY_SERIALIZATION_KEYHASH, a, &desc));
  dds_ostreamBE_fini (&osbe, a);
}

CU_Test(ddsc_cdrstream, direct_keyhash_zero_stride_sequence)
{
  /* Direct KeyHash recovery requires a nonzero per-element budget charge.
     A dynamically built descriptor can give an empty struct a zero stride. */
  static const uint32_t ops[] = {
    DDS_OP_ADR | DDS_OP_FLAG_KEY | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU, 0, 0, (4u << 16) + 5u,
    DDS_OP_RTS, DDS_OP_RTS
  };
  static const dds_key_descriptor_t keys[] = { { .m_name = "elements", .m_offset = 0, .m_idx = 0 } };
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_init_with_nops (&desc, a, sizeof (dds_sequence_t), dds_alignof (dds_sequence_t), 0,
    ops, sizeof (ops) / sizeof (ops[0]), keys, 1), DDS_RETCODE_OK);
  for (uint32_t n = 0; n <= 1; n++)
  {
    uint8_t placeholder = 0;
    dds_sequence_t src = { ._length = n, ._maximum = n, ._buffer = &placeholder }, dst = { 0 };
    unsigned char hash[DDS_FIXED_KEY_MAX_SIZE] = { 0 };
    write_empty_sequence_keyhash (hash, &src, &desc);
    CU_ASSERT_EQ (dds_stream_read_keyhash (hash, &dst, a, &desc, DDS_STREAM_NORMALIZE_FLAG_NONE), n == 0);
    CU_ASSERT_EQ (dst._length, 0);
    CU_ASSERT (dst._buffer == NULL);
    dds_stream_free_sample (&dst, a, desc.ops.ops);
  }
  dds_cdrstream_desc_fini (&desc, a);
}

static void *empty_element_malloc (size_t size)
{
  /* The external-sequence test also allocates the sequence header. */
  CU_ASSERT (size == 1 || size == sizeof (dds_sequence_t));
  return dds_alloc (size);
}

static void *empty_element_realloc (void *ptr, size_t size)
{
  CU_ASSERT_EQ (size, 1);
  return dds_realloc (ptr, size);
}

CU_Test (ddsc_cdrstream, allocate_zero_stride_external_sequence)
{
  /* Reading the newly allocated sequence uses malloc for its element buffer.
     Reading into an existing sequence exercises realloc in the test below. */
  static const uint32_t ops[] = {
    DDS_OP_ADR | DDS_OP_FLAG_EXT | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU,
      0, 0, (4u << 16) + 5u,
    DDS_OP_RTS, DDS_OP_RTS
  };
  const struct dds_cdrstream_allocator a = { empty_element_malloc, empty_element_realloc, dds_free };
  const uint32_t cdr[] = { 4, 3 };
  dds_sequence_t *seq = NULL;
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, XCDR2);
  CU_ASSERT_FATAL (dds_stream_read (&is, (char *) &seq, &a, ops) == ops + 4);
  CU_ASSERT_EQ (is.m_index, sizeof (cdr));
  CU_ASSERT_FATAL (seq != NULL);
  CU_ASSERT_EQ (seq->_length, 3);
  CU_ASSERT (seq->_buffer != NULL);
  dds_stream_free_sample (&seq, &a, ops);
}

CU_TheoryDataPoints (ddsc_cdrstream, normalize_zero_stride_sequence) = {
  CU_DataPoints (uint32_t, XCDR1, XCDR1, XCDR2, XCDR2),
  CU_DataPoints (bool, false, true, false, true)
};

CU_Theory ((uint32_t version, bool swap), ddsc_cdrstream, normalize_zero_stride_sequence)
{
  struct sample {
    dds_sequence_t elements;
    uint32_t marker;
  };
  /* Match the zero native stride of a dynamically built empty final struct.
     The following member must remain readable even for a nonempty sequence. */
  static const uint32_t ops[] = {
    DDS_OP_ADR | DDS_OP_FLAG_KEY | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU,
      offsetof (struct sample, elements), 0, (4u << 16) + 7u,
    DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (struct sample, marker),
    DDS_OP_RTS, DDS_OP_RTS
  };
  static const dds_key_descriptor_t keys[] = { { .m_name = "elements", .m_offset = 0, .m_idx = 0 } };
  static const uint32_t lengths[] = { 0, 1, 3 };
  const struct dds_cdrstream_allocator sample_allocator = { empty_element_malloc, empty_element_realloc, dds_free };
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_init_with_nops (&desc, a, sizeof (struct sample), dds_alignof (struct sample), 0,
    ops, sizeof (ops) / sizeof (ops[0]), keys, 1), DDS_RETCODE_OK);
  struct sample dst = { 0 };
  for (size_t n = 0; n < sizeof (lengths) / sizeof (lengths[0]); n++)
  {
    /* XCDR2 adds a collection DHEADER covering only the length word. */
    const uint32_t expected[] = { 4, lengths[n], 0x12345678 };
    const uint32_t first = (version == XCDR1) ? 1 : 0;
    const uint32_t size = (uint32_t) sizeof (expected) - first * (uint32_t) sizeof (expected[0]);
    /* Swap all of expected rather than the first size bytes of cdr: gcc's
       analyzer cannot bound a loop over size / 4 and reports an overflow. */
    uint32_t input[sizeof (expected) / sizeof (expected[0])];
    for (size_t i = 0; i < sizeof (expected) / sizeof (expected[0]); i++)
      input[i] = swap ? ddsrt_bswap4u (expected[i]) : expected[i];
    uint32_t cdr[3];
    memcpy (cdr, input + first, size);
    uint32_t actual_size = 0;
    const enum dds_stream_normalize_result res = dds_stream_normalize (cdr, size, swap, version, &desc, false, &actual_size);
    CU_ASSERT_EQ (res, DDS_STREAM_NORMALIZE_SUCCESS);
    if (res != DDS_STREAM_NORMALIZE_SUCCESS)
      continue;
    CU_ASSERT_EQ_FATAL (actual_size, size);
    CU_ASSERT_MEMEQ_FATAL (cdr, actual_size, expected + first, size);

    dds_istream_t is;
    dds_istream_init_well_formed (&is, actual_size, cdr, version);
    dds_stream_read_sample (&is, &dst, &sample_allocator, &desc);
    CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
    CU_ASSERT_EQ_FATAL (dst.elements._length, lengths[n]);
    CU_ASSERT_EQ_FATAL (dst.elements._buffer != NULL, lengths[n] > 0);
    CU_ASSERT_EQ_FATAL (dst.marker, 0x12345678);

    dds_ostream_t os;
    dds_ostream_init (&os, a, 0, version);
    CU_ASSERT_EQ (dds_stream_getsize_sample ((const char *) &dst, &desc, version), size);
    CU_ASSERT_FATAL (dds_stream_write_sample (&os, a, &dst, &desc));
    CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected + first, size);
    dds_ostream_fini (&os, a);

    /* A caller-owned sequence can retain fewer elements than arrived. */
    uint8_t storage = 0xa5;
    struct sample borrowed = { .elements = { ._buffer = &storage, ._maximum = 1 } };
    dds_istream_init_well_formed (&is, size, cdr, version);
    dds_stream_read_sample (&is, &borrowed, &sample_allocator, &desc);
    CU_ASSERT_EQ (borrowed.elements._length, lengths[n] > 0 ? 1 : 0);
    CU_ASSERT_EQ (borrowed.elements._buffer, &storage);
    CU_ASSERT (!borrowed.elements._release);
    CU_ASSERT_EQ (storage, 0xa5);
    CU_ASSERT_EQ (borrowed.marker, dst.marker);
    CU_ASSERT_EQ (is.m_index, size);
  }
  dds_stream_free_sample (&dst, &sample_allocator, desc.ops.ops);
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test (ddsc_cdrstream, zero_stride_appendable_sequence)
{
  /* A zero-stride appendable element still has its own DHEADER in XCDR2. */
  static const uint32_t ops[] = {
    DDS_OP_ADR | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU, 0, 0, (4u << 16) + 5u,
    DDS_OP_RTS, DDS_OP_DLC, DDS_OP_RTS
  };
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_init_with_nops (&desc, a, sizeof (dds_sequence_t), dds_alignof (dds_sequence_t),
    0, ops, sizeof (ops) / sizeof (ops[0]), NULL, 0), DDS_RETCODE_OK);
  const uint32_t expected[] = { 12, 2, 0, 0 };
  uint8_t placeholder = 0;
  dds_sequence_t src = { ._length = 2, ._maximum = 2, ._buffer = &placeholder };
  dds_ostream_t os;
  dds_ostream_init (&os, a, 0, XCDR2);
  CU_ASSERT_EQ (dds_stream_getsize_sample ((const char *) &src, &desc, XCDR2), sizeof (expected));
  CU_ASSERT_FATAL (dds_stream_write_sample (&os, a, &src, &desc));
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));
  uint32_t size;
  CU_ASSERT_EQ_FATAL (dds_stream_normalize (os.m_buffer, os.m_index, false, XCDR2, &desc, false, &size), DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (size, sizeof (expected));
  dds_istream_t is;
  dds_istream_init_well_formed (&is, size, os.m_buffer, XCDR2);
  dds_sequence_t dst = { 0 };
  dds_stream_read_sample (&is, &dst, a, &desc);
  CU_ASSERT_EQ (dst._length, 2);
  CU_ASSERT_NEQ (dst._buffer, NULL);
  CU_ASSERT_EQ (is.m_index, size);
  dds_stream_free_sample (&dst, a, ops);
  dds_ostream_fini (&os, a);
  dds_cdrstream_desc_fini (&desc, a);
}

#define D(n) (&CdrStreamKeyExt_ ## n ## _desc)
CU_Test(ddsc_cdrstream, key_flags_ext)
{
  static const struct {
    const dds_topic_descriptor_t *desc;
    bool key_appendable;
    bool key_mutable;
  } tests[] = {
    { D(t1), false, false },
    { D(t1a), false, false },
    { D(t2), true, false },
    { D(t3), false, true },
    { D(t4), false, false },
    { D(t4a), true, false },
    { D(t4b), true, false },
    { D(t5), false, false },
    { D(t5a), false, true },
    { D(t5b), false, true },
    { D(t6), true, false },
    { D(t6a), true, true },
    { D(t6b), true, true },
  };

  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++) {
    tprintf ("running test for type: %s\n", tests[i].desc->m_typename);
    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    uint32_t key_flags = desc.flagset;
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_KEY_APPENDABLE) != 0, tests[i].key_appendable);
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_KEY_MUTABLE) != 0, tests[i].key_mutable);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef D

static ddsrt_hh_hash_fn layout_hash;
static uint32_t layout_lookups;

static uint32_t count_layout_lookup (const void *key)
{
  layout_lookups++;
  return layout_hash (key);
}

CU_Test(ddsc_cdrstream, shared_union_key_size)
{
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeySize_shared_union_key_desc), DDS_RETCODE_OK);
  CU_ASSERT_FATAL (desc.member_ids.has_keyholder_layouts != 0);
  /* Each of four unions has three labels for the same arm. Count canonical
     layout lookups on this descriptor only, independently of machine speed. */
  layout_hash = desc.member_ids.table->hash;
  desc.member_ids.table->hash = count_layout_lookup;
  layout_lookups = 0;
  uint32_t sz1, sz2;
  const uint32_t flags = dds_stream_descriptor_flags (&desc, 0, &sz1, &sz2);
  desc.member_ids.table->hash = layout_hash;
  tprintf ("shared union layout lookups: %"PRIu32"\n", layout_lookups);
  CU_ASSERT_LEQ (layout_lookups, 8);
  CU_ASSERT_EQ (sz1, 6);
  CU_ASSERT_EQ (sz2, 6);
  CU_ASSERT (flags & DDS_TOPIC_FIXED_KEY_XCDR2_KEYHASH);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

#define D(n) (&CdrStreamKeyFlags_ ## n ## _desc)
CU_Test(ddsc_cdrstream, key_flags_various)
{
  static const struct {
    const dds_topic_descriptor_t *desc;
    bool key_array_non_prim;
  } tests[] = {
    { D(t1), true },
  };

  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++) {
    tprintf ("running test for type: %s\n", tests[i].desc->m_typename);
    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    uint32_t key_flags = desc.flagset;
    CU_ASSERT_EQ_FATAL ((key_flags & DDS_TOPIC_KEY_ARRAY_NONPRIM) != 0, tests[i].key_array_non_prim);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef D

typedef struct MutStructSeq
{
  dds_sequence_long b;
  uint8_t c;
} MutStructSeq;

typedef struct ExternMutStructSeq
{
  struct MutStructSeq * x;
} ExternMutStructSeq;

static const uint32_t ExternMutStructSeq_ops [] =
{
  /* ExternMutStructSeq */
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_FLAG_OPT | DDS_OP_FLAG_EXT | DDS_OP_TYPE_EXT, offsetof (ExternMutStructSeq, x), (4u << 16u) + 5u /* MutStructSeq */, sizeof (MutStructSeq),
  DDS_OP_RTS,

  /* MutStructSeq */
  DDS_OP_PLC,
  DDS_OP_PLM | 5, 1u,
  DDS_OP_PLM | 6, 2u,
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_4BY | DDS_OP_FLAG_SGN, offsetof (MutStructSeq, b),
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_1BY, offsetof (MutStructSeq, c),
  DDS_OP_RTS
};

CU_Test(ddsc_cdrstream, init_sequence_in_external_struct)
{
  static ALIGNED_CDR_BUFFER_INIT (cdr,
    0x0d, 0x00, 0x00, 0x00, // 13 bytes follow for ExternMutStructSeq
    0x01, 0x00, 0x00, 0x00, // optional member present + 3x pad
    0x05, 0x00, 0x00, 0x00, // 5 bytes follow for MutStructSeq
    0x02, 0x00, 0x00, 0x00, // EM: id=2, length code 0 = 1B
    0x7b                    // 123: magic value for "c"
  );
  struct dds_cdrstream_desc descr;
  memset (&descr, 0, sizeof (descr));
  dds_cdrstream_desc_init_with_nops (&descr, &dds_cdrstream_default_allocator, sizeof (ExternMutStructSeq), dds_alignof (ExternMutStructSeq), 0, ExternMutStructSeq_ops, sizeof (ExternMutStructSeq_ops) / sizeof (ExternMutStructSeq_ops[0]), NULL, 0);
  uint32_t actual_size;
  const bool byteswap = (DDSRT_ENDIAN != DDSRT_LITTLE_ENDIAN);
  const enum dds_stream_normalize_result norm_ok = dds_stream_normalize (cdr.data, sizeof (cdr.data), byteswap, DDSI_RTPS_CDR_ENC_VERSION_2, &descr, false, &actual_size);
  CU_ASSERT_FATAL (norm_ok == DDS_STREAM_NORMALIZE_SUCCESS && actual_size == sizeof (cdr.data));
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr.data), cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  ExternMutStructSeq * sample = ddsrt_calloc (1, sizeof (*sample));
  dds_stream_read_sample (&is, sample, &dds_cdrstream_default_allocator, &descr);
  dds_stream_free_sample (sample, &dds_cdrstream_default_allocator, descr.ops.ops);
  ddsrt_free (sample);
  dds_cdrstream_desc_fini (&descr, &dds_cdrstream_default_allocator);
}


#define D(n) (&CdrStreamChecking_ ## n ## _desc)
#define C(n) &(CdrStreamChecking_ ## n)
CU_Test (ddsc_cdrstream, check_write_reject)
{
  // Most are for checking it rejects something, but for example with @external
  // it needs to accept null pointers in some cases.  Hence the handful of cases
  // that are expected to result in correct CDR
  const union { CdrStreamChecking_en2 u; int i; } out_of_range_enum = { .i = 1 };
  const struct {
    const dds_topic_descriptor_t *desc;
    const void *sample;
    const char *description;
    uint32_t cdrsize_if_ok;
    const uint8_t *cdr_if_ok;
  } tests[] = {
    { D(t1), C(t1){.f1={._length=2,._buffer=(uint8_t[]){1,2}}}, "oversize sequence" },
    { D(t1), C(t1){.f1={._length=1,._buffer=NULL}}, "non-empty sequence with null pointer" },
    { D(t2), C(t2){.f1=out_of_range_enum.u}, "out-of-range enum" },
    { D(t3), C(t3){.f1=2}, "out-of-range bitmask" },
    { D(t4), C(t4){.f1=NULL}, "@external w/ null pointer" },
    { D(t4a), C(t4a){.f1=NULL}, "@external @optional w/ null pointer", 1, (uint8_t[]){0} },
    { D(t4b), C(t4b){.f1=NULL}, "@external string w/ null pointer", 5, (uint8_t[]){SER32(1),0} },
    { D(t5), C(t5){.f1={._d=0,._u={.c0=NULL}}}, "union with @external w/ null pointer" },
    { D(t5), C(t5){.f1={._d=1,._u={.c1=NULL}}}, "union with @external string w/ null pointer", 9, (uint8_t[]){1, 0,0,0, SER32(1),0} },
    { D(t6), C(t6x){.f1=0}, "boolean 0", 1, (uint8_t[]){0} },
    { D(t6), C(t6x){.f1=1}, "boolean 1", 1, (uint8_t[]){1} },
    { D(t6), C(t6x){.f1=2}, "boolean 2", 1, (uint8_t[]){1} },
    { D(t6), C(t6x){.f1=255}, "boolean 255", 1, (uint8_t[]){1} },
    { D(t7), C(t7x){.f1={._d=0,._u={.c1=3}}}, "disc bool 0", 1, (uint8_t[]){0} },
    { D(t7), C(t7x){.f1={._d=1,._u={.c1=3}}}, "disc bool 1", 2, (uint8_t[]){1,1} },
    { D(t7), C(t7x){.f1={._d=2,._u={.c1=3}}}, "disc bool 2", 2, (uint8_t[]){1,1} },
    { D(t7), C(t7x){.f1={._d=255,._u={.c1=3}}}, "disc bool 255", 2, (uint8_t[]){1,1} },
    { D(t8), C(t8x){.f1={0,0}}, "boolean arr 0", 2, (uint8_t[]){0,0} },
    { D(t8), C(t8x){.f1={1,1}}, "boolean arr 1", 2, (uint8_t[]){1,1} },
    { D(t8), C(t8x){.f1={1,2}}, "boolean arr 2", 2, (uint8_t[]){1,1} },
    { D(t8), C(t8x){.f1={255,2}}, "boolean arr 255", 2, (uint8_t[]){1,1} }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    const uint32_t xcdr_version = DDSI_RTPS_CDR_ENC_VERSION_2;
    tprintf("running test for desc %s: %s\n", tests[i].desc->m_typename, tests[i].description);

    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    assert (desc.ops.ops);

    size_t size = dds_stream_getsize_sample (tests[i].sample, &desc, xcdr_version);
    dds_ostream_t os = { .m_xcdr_version = xcdr_version };
    bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, tests[i].sample, &desc);
    CU_ASSERT_FATAL (ret == (tests[i].cdr_if_ok != NULL));
    if (tests[i].cdr_if_ok)
    {
      CU_ASSERT_EQ_FATAL (size, os.m_index);
      CU_ASSERT_MEMEQ_FATAL (tests[i].cdr_if_ok, tests[i].cdrsize_if_ok, os.m_buffer, os.m_index);
    }

    if (desc.keys.nkeys)
    {
      // Repeat with key serialization: type and data are so simple that the result should
      // be exactly the same as for the full sample. The point is to check that the key
      // serialization handling also handles these edge cases correctly.
      size = dds_stream_getsize_key (tests[i].sample, &desc, xcdr_version);
      os.m_index = 0;
      ret = dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, tests[i].sample, &desc);
      CU_ASSERT_FATAL (ret == (tests[i].cdr_if_ok != NULL));
      if (tests[i].cdr_if_ok)
      {
        CU_ASSERT_EQ_FATAL (size, os.m_index);
        CU_ASSERT_MEMEQ_FATAL (tests[i].cdr_if_ok, tests[i].cdrsize_if_ok, os.m_buffer, os.m_index);
      }
    }

    dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef C
#undef D


#define D(n) (&CdrStreamChecking_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_normalize_boolean)
{
  // Need to verify that stream_normalize cleans up the booleans
  const struct {
    const dds_topic_descriptor_t *desc;
    const char *description;
    uint32_t cdrsize;
    const uint8_t *cdr;
    const uint8_t *ncdr;
  } tests[] = {
    { D(t6), "boolean 0", 1, (uint8_t[]){0}, (uint8_t[]){0} },
    { D(t6), "boolean 1", 1, (uint8_t[]){1}, (uint8_t[]){1} },
    { D(t6), "boolean 2", 1, (uint8_t[]){2}, (uint8_t[]){1} },
    { D(t6), "boolean 255", 1, (uint8_t[]){255}, (uint8_t[]){1} },
    { D(t7), "disc bool 0", 1, (uint8_t[]){0}, (uint8_t[]){0} },
    // also check correct label is entered by checking it normalizes the bool there, too
    { D(t7), "disc bool 1", 2, (uint8_t[]){1,3}, (uint8_t[]){1,1} },
    { D(t7), "disc bool 2", 2, (uint8_t[]){2,3}, (uint8_t[]){1,1} },
    { D(t7), "disc bool 255", 2, (uint8_t[]){255,3}, (uint8_t[]){1,1} },
    { D(t8), "boolean arr 0", 2, (uint8_t[]){0,0}, (uint8_t[]){0,0} },
    { D(t8), "boolean arr 1", 2, (uint8_t[]){1,1}, (uint8_t[]){1,1} },
    { D(t8), "boolean arr 2", 2, (uint8_t[]){1,2}, (uint8_t[]){1,1} },
    { D(t8), "boolean arr 255", 2, (uint8_t[]){255,1}, (uint8_t[]){1,1} }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test for desc %s: %s\n", tests[i].desc->m_typename, tests[i].description);

    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    assert (desc.ops.ops);

    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    uint32_t act_size;
    enum dds_stream_normalize_result ret = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &act_size);
    CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_MEMEQ_FATAL (cdr, act_size, tests[i].ncdr, tests[i].cdrsize);
    if (desc.keys.nkeys)
    {
      ret = dds_stream_normalize (cdr, tests[i].cdrsize, true, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &act_size);
      CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
      CU_ASSERT_MEMEQ_FATAL (cdr, act_size, tests[i].ncdr, tests[i].cdrsize);
    }
    ddsrt_free (cdr);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef D

typedef struct CdrStreamEnumMeta {
  uint32_t e;
} CdrStreamEnumMeta;

#define CDRSTREAM_ENUM_META_INSN32 (DDS_OP_ADR | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT))
#define CDRSTREAM_ENUM_META_INSN8 (DDS_OP_ADR | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (0u << DDS_OP_FLAG_SZ_SHIFT))

static const uint32_t CdrStreamEnumMeta_ops[] = {
  CDRSTREAM_ENUM_META_INSN32, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMetaKey_ops[] = {
  CDRSTREAM_ENUM_META_INSN32 | DDS_OP_FLAG_KEY, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

static const dds_key_descriptor_t CdrStreamEnumMeta_keys[] = {
  { .m_name = "e", .m_offset = 0u, .m_idx = 0u }
};

static const uint32_t CdrStreamEnumMetaReject_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | DDS_OP_FLAG_TYPE_TC_TRIM | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMetaOld_ops[] = {
  CDRSTREAM_ENUM_META_INSN32, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMeta8_ops[] = {
  CDRSTREAM_ENUM_META_INSN8, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, UINT32_MAX, 1u, 0xffu,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMeta8Key_ops[] = {
  CDRSTREAM_ENUM_META_INSN8 | DDS_OP_FLAG_KEY, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, UINT32_MAX, 1u, 0xffu,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

typedef struct CdrStreamEnumArrayMeta {
  uint32_t e[3];
} CdrStreamEnumArrayMeta;

static const uint32_t CdrStreamEnumArrayMeta_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_ARR | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumArrayMeta, e), 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_RTS
};

typedef struct CdrStreamEnumAppendableDefaultMeta {
  uint32_t a;
  uint32_t e;
} CdrStreamEnumAppendableDefaultMeta;

typedef struct CdrStreamEnumUnionDefaultMeta {
  uint32_t d;
  union {
    uint32_t e;
  } u;
} CdrStreamEnumUnionDefaultMeta;

static const uint32_t CdrStreamEnumAppendableDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (CdrStreamEnumAppendableDefaultMeta, a),
  CDRSTREAM_ENUM_META_INSN32, offsetof (CdrStreamEnumAppendableDefaultMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 3u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumAppendableDefaultMetaKey_ops[] = {
  DDS_OP_DLC,
  CDRSTREAM_ENUM_META_INSN32 | DDS_OP_FLAG_KEY, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_KOF | 1u, 1u,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 1u, 0u,
  DDS_OP_RTS
};

static const dds_key_descriptor_t CdrStreamEnumAppendableDefaultMetaKey_keys[] = {
  { .m_name = "e", .m_offset = 5u, .m_idx = 0u }
};

static const uint32_t CdrStreamEnumArrayAppendableDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_ARR | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumArrayMeta, e), 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 1u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMutableDefaultMeta_ops[] = {
  DDS_OP_PLC,
  DDS_OP_PLM | 3u, 7u,
  DDS_OP_RTS,
  CDRSTREAM_ENUM_META_INSN32, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 4u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumMutableDefaultMetaKey_ops[] = {
  DDS_OP_PLC,
  DDS_OP_PLM | 3u, 7u,
  DDS_OP_RTS,
  CDRSTREAM_ENUM_META_INSN32 | DDS_OP_FLAG_KEY, offsetof (CdrStreamEnumMeta, e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_KOF | 1u, 4u,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 4u, 0u,
  DDS_OP_RTS
};

static const dds_key_descriptor_t CdrStreamEnumMutableDefaultMetaKey_keys[] = {
  { .m_name = "e", .m_offset = 8u, .m_idx = 0u }
};

static const uint32_t CdrStreamEnumUnionAppendableDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 1u, 0u,
  DDS_OP_EVM | 6u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumUnionAppendableNegativeDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (0u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (0u << DDS_OP_FLAG_SZ_SHIFT), 0xffu, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, UINT32_MAX, 1u, 0xffu,
  DDS_OP_RTS,
  DDS_OP_EVM | 1u, 0u,
  DDS_OP_EVM | 6u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumUnionFinalDiscUseDefaultMeta_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 0u, 0u,
  DDS_OP_EVM | 5u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamEnumUnionMutableDefaultMeta_ops[] = {
  DDS_OP_PLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_MID | 6u, 123u,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 1u, 0u,
  DDS_OP_EVM | 6u, 0u,
  DDS_OP_RTS
};

typedef struct CdrStreamEnumUnionStructMeta {
  uint32_t before;
  CdrStreamEnumUnionDefaultMeta u;
  uint32_t after;
} CdrStreamEnumUnionStructMeta;

typedef struct CdrStreamMutableUnionKeySkipMeta {
  uint32_t k;
  CdrStreamEnumUnionDefaultMeta u;
} CdrStreamMutableUnionKeySkipMeta;

typedef struct CdrStreamUint8MutableUnionKeyMeta {
  uint8_t d;
  union {
    int16_t i16;
    int32_t i32;
    int64_t i64;
  } u;
} CdrStreamUint8MutableUnionKeyMeta;

typedef struct CdrStreamMutableStructUnionKeyMeta {
  CdrStreamUint8MutableUnionKeyMeta x1;
} CdrStreamMutableStructUnionKeyMeta;

static const uint32_t CdrStreamMutableUnionKeySkipMeta_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_4BY | DDS_OP_FLAG_KEY, offsetof (CdrStreamMutableUnionKeySkipMeta, k),
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (CdrStreamMutableUnionKeySkipMeta, u), (3u << 16u) + 4u,
  DDS_OP_RTS,
  DDS_OP_PLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_MID | 12u, 123u,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 7u, 0u,
  DDS_OP_EVM | 12u, 0u,
  DDS_OP_RTS
};

static const dds_key_descriptor_t CdrStreamMutableUnionKeySkipMeta_keys[] = {
  { .m_name = "k", .m_offset = 0u, .m_idx = 0u }
};

static const uint32_t CdrStreamMutableStructUnionKeyMeta_writer_ops[] = {
  DDS_OP_PLC,
  DDS_OP_PLM | 3u, 0u,
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_EXT | DDS_OP_FLAG_KEY, offsetof (CdrStreamMutableStructUnionKeyMeta, x1), (3u << 16u) + 4u,
  DDS_OP_RTS,
  DDS_OP_PLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_1BY | DDS_OP_FLAG_KEY | DDS_OP_FLAG_MU,
    offsetof (CdrStreamUint8MutableUnionKeyMeta, d), 2u, (12u << 16u) + 4u,
  DDS_OP_JEQ4 | DDS_OP_TYPE_2BY | DDS_OP_FLAG_SGN, 1u, offsetof (CdrStreamUint8MutableUnionKeyMeta, u.i16), UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_4BY | DDS_OP_FLAG_SGN, 2u, offsetof (CdrStreamUint8MutableUnionKeyMeta, u.i32), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_KOF | 2u, 4u, 1u,
  DDS_OP_MID | 13u, 1u,
  DDS_OP_MID | 17u, 2u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamMutableStructUnionKeyMeta_reader_ops[] = {
  DDS_OP_PLC,
  DDS_OP_PLM | 3u, 0u,
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_EXT | DDS_OP_FLAG_KEY, offsetof (CdrStreamMutableStructUnionKeyMeta, x1), (3u << 16u) + 4u,
  DDS_OP_RTS,
  DDS_OP_PLC,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_1BY | DDS_OP_FLAG_KEY | DDS_OP_FLAG_MU,
    offsetof (CdrStreamUint8MutableUnionKeyMeta, d), 3u, (16u << 16u) + 4u,
  DDS_OP_JEQ4 | DDS_OP_TYPE_2BY | DDS_OP_FLAG_SGN, 1u, offsetof (CdrStreamUint8MutableUnionKeyMeta, u.i16), UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_4BY | DDS_OP_FLAG_SGN, 2u, offsetof (CdrStreamUint8MutableUnionKeyMeta, u.i32), UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_8BY | DDS_OP_FLAG_SGN, 3u, offsetof (CdrStreamUint8MutableUnionKeyMeta, u.i64), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_KOF | 2u, 4u, 1u,
  DDS_OP_MID | 13u, 1u,
  DDS_OP_MID | 17u, 2u,
  DDS_OP_MID | 21u, 3u,
  DDS_OP_RTS
};

static const dds_key_descriptor_t CdrStreamMutableStructUnionKeyMeta_writer_keys[] = {
  { .m_name = "x1._d", .m_offset = 22u, .m_idx = 0u }
};

static const dds_key_descriptor_t CdrStreamMutableStructUnionKeyMeta_reader_keys[] = {
  { .m_name = "x1._d", .m_offset = 26u, .m_idx = 0u }
};

static const uint32_t CdrStreamFinalStructUnionLastDiscUseDefaultMeta_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (CdrStreamEnumUnionStructMeta, before),
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (CdrStreamEnumUnionStructMeta, u), (3u << 16u) + 4u,
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 6u, 0u,
  DDS_OP_EVM | 11u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamFinalStructUnionThenMemberDiscUseDefaultMeta_ops[] = {
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (CdrStreamEnumUnionStructMeta, u), (3u << 16u) + 6u,
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (CdrStreamEnumUnionStructMeta, after),
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 6u, 0u,
  DDS_OP_EVM | 11u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamAppendableStructUnionLastDiscUseDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (CdrStreamEnumUnionStructMeta, before),
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (CdrStreamEnumUnionStructMeta, u), (3u << 16u) + 4u,
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 7u, 0u,
  DDS_OP_EVM | 12u, 0u,
  DDS_OP_RTS
};

static const uint32_t CdrStreamAppendableStructUnionThenMemberDiscUseDefaultMeta_ops[] = {
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_EXT, offsetof (CdrStreamEnumUnionStructMeta, u), (3u << 16u) + 6u,
  DDS_OP_ADR | DDS_OP_TYPE_4BY, offsetof (CdrStreamEnumUnionStructMeta, after),
  DDS_OP_RTS,
  DDS_OP_ADR | DDS_OP_TYPE_UNI | DDS_OP_SUBTYPE_ENU | DDS_OP_FLAG_SUBTYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), offsetof (CdrStreamEnumUnionDefaultMeta, d), 1u, (9u << 16u) + 5u, UINT32_MAX,
  DDS_OP_JEQ4 | DDS_OP_TYPE_ENU | DDS_OP_FLAG_TYPE_TC_DEF | (2u << DDS_OP_FLAG_SZ_SHIFT), 3u, offsetof (CdrStreamEnumUnionDefaultMeta, u.e), UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVS | 0u, 3u, 3u, 1u, 3u, UINT32_MAX,
  DDS_OP_RTS,
  DDS_OP_EVM | 7u, 0u,
  DDS_OP_EVM | 12u, 0u,
  DDS_OP_RTS
};

CU_Test (ddsc_cdrstream, check_normalize_enum_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMeta_ops, sizeof (CdrStreamEnumMeta_ops) / sizeof (CdrStreamEnumMeta_ops[0]), NULL, 0);

  uint32_t actual_size = 0;
  uint32_t cdr = 2u;
  enum dds_stream_normalize_result ret = dds_stream_normalize (&cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (cdr, 3u);

  cdr = UINT32_MAX;
  ret = dds_stream_normalize (&cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (cdr, UINT32_MAX);

  cdr = ddsrt_bswap4u (2u);
  ret = dds_stream_normalize (&cdr, sizeof (cdr), true, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (cdr, 3u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);

  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMetaKey_ops, sizeof (CdrStreamEnumMetaKey_ops) / sizeof (CdrStreamEnumMetaKey_ops[0]), CdrStreamEnumMeta_keys, 1);
  cdr = UINT32_MAX;
  ret = dds_stream_normalize (&cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, true, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (cdr, UINT32_MAX);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_normalize_enum_value_metadata_reject)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMetaReject_ops, sizeof (CdrStreamEnumMetaReject_ops) / sizeof (CdrStreamEnumMetaReject_ops[0]), NULL, 0);

  uint32_t actual_size = 0;
  uint32_t cdr = 2u;
  const enum dds_stream_normalize_result ret = dds_stream_normalize (&cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_ERROR);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_normalize_enum_value_metadata_old_descriptor)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMetaOld_ops, sizeof (CdrStreamEnumMetaOld_ops) / sizeof (CdrStreamEnumMetaOld_ops[0]), NULL, 0);

  uint32_t actual_size = 0;
  uint32_t cdr = 2u;
  const enum dds_stream_normalize_result ret = dds_stream_normalize (&cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (cdr, 2u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_normalize_enum_array_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumArrayMeta), dds_alignof (CdrStreamEnumArrayMeta), 0, CdrStreamEnumArrayMeta_ops, sizeof (CdrStreamEnumArrayMeta_ops) / sizeof (CdrStreamEnumArrayMeta_ops[0]), NULL, 0);

  uint32_t actual_size = 0;
  uint32_t cdr[] = { 12u, 1u, 2u, UINT32_MAX };
  const enum dds_stream_normalize_result ret = dds_stream_normalize (cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (cdr[1], 1u);
  CU_ASSERT_EQ_FATAL (cdr[2], 3u);
  CU_ASSERT_EQ_FATAL (cdr[3], UINT32_MAX);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_normalize_generated_enum_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &TestIdl_MsgUnion_desc);

  uint32_t actual_size = 0;
  uint32_t valid[] = { TestIdl_KIND1_1, TestIdl_KIND2_10, TestIdl_KIND3_1, TestIdl_KIND2_6 };
  enum dds_stream_normalize_result ret = dds_stream_normalize (valid, sizeof (valid), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (valid));

  uint32_t invalid_field[] = { TestIdl_KIND1_1, 2u, TestIdl_KIND3_1, TestIdl_KIND2_6 };
  ret = dds_stream_normalize (invalid_field, sizeof (invalid_field), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_ERROR);

  uint32_t invalid_union_field[] = { TestIdl_KIND1_1, TestIdl_KIND2_10, TestIdl_KIND3_1, 2u };
  ret = dds_stream_normalize (invalid_union_field, sizeof (invalid_union_field), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_ERROR);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMeta_ops, sizeof (CdrStreamEnumMeta_ops) / sizeof (CdrStreamEnumMeta_ops[0]), NULL, 0);

  CU_ASSERT_EQ_FATAL (dds_stream_check_optimize (&desc, XCDR1), 0u);
  CU_ASSERT_EQ_FATAL (dds_stream_check_optimize (&desc, XCDR2), 0u);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumMeta sample = { .e = 3u };
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected_3[] = { SER32 (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected_3, sizeof (expected_3));

  os.m_index = 0;
  sample.e = UINT32_MAX;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected_max[] = { SER32 (UINT32_MAX) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected_max, sizeof (expected_max));

  os.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

  dds_ostreamBE_t osbe;
  dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  sample.e = 3u;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected_3_be[] = { SER32BE (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, expected_3_be, sizeof (expected_3_be));

  osbe.x.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_value_metadata_8bit_signed)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMeta8_ops, sizeof (CdrStreamEnumMeta8_ops) / sizeof (CdrStreamEnumMeta8_ops[0]), NULL, 0);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumMeta sample = { .e = UINT32_MAX };
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected[] = { 0xffu };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  os.m_index = 0;
  sample.e = 0xffu;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

  dds_ostreamBE_t osbe;
  dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  sample.e = UINT32_MAX;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, expected, sizeof (expected));

  osbe.x.m_index = 0;
  sample.e = 0xffu;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, read_enum_value_metadata_8bit_signed)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMeta8_ops, sizeof (CdrStreamEnumMeta8_ops) / sizeof (CdrStreamEnumMeta8_ops[0]), NULL, 0);

  ALIGNED_CDR_BUFFER_INIT (cdr, 0xffu);
  CdrStreamEnumMeta sample = { .e = 0u };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr.data), cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr.data));
  CU_ASSERT_EQ_FATAL (sample.e, UINT32_MAX);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, extract_enum_key_metadata_8bit_signed)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMeta8Key_ops, sizeof (CdrStreamEnumMeta8Key_ops) / sizeof (CdrStreamEnumMeta8Key_ops[0]), CdrStreamEnumMeta_keys, 1);

  ALIGNED_CDR_BUFFER_INIT (cdr, 0xffu);
  const uint8_t expected[] = { 0xffu };
  dds_istream_t is;
  dds_ostream_t os;
  dds_istream_init_well_formed (&is, sizeof (cdr.data), cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  bool ret = dds_stream_extract_key_from_data (&is, &os, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr.data));
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));
  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

  dds_ostreamBE_t osbe;
  dds_istream_init_well_formed (&is, sizeof (cdr.data), cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  ret = dds_stream_extract_keyBE_from_data (&is, &osbe, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr.data));
  CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, expected, sizeof (expected));
  dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_mutable_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMutableDefaultMeta_ops, sizeof (CdrStreamEnumMutableDefaultMeta_ops) / sizeof (CdrStreamEnumMutableDefaultMeta_ops[0]), NULL, 0);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumMeta sample = { .e = 3u };
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected[] = { SER_DHEADER (8u), SER_EMHEADER (0, 2, 7), SER32 (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  os.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);
  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

  dds_ostreamBE_t osbe;
  dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  sample.e = 3u;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected_be[] = { SER_DHEADERBE (8u), SER32BE ((2u << 28) | 7u), SER32BE (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, expected_be, sizeof (expected_be));

  osbe.x.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_sampleBE (&osbe, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_value_metadata_old_descriptor)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMetaOld_ops, sizeof (CdrStreamEnumMetaOld_ops) / sizeof (CdrStreamEnumMetaOld_ops[0]), NULL, 0);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumMeta sample = { .e = 2u };
  const bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected[] = { SER32 (2u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_array_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumArrayMeta), dds_alignof (CdrStreamEnumArrayMeta), 0, CdrStreamEnumArrayMeta_ops, sizeof (CdrStreamEnumArrayMeta_ops) / sizeof (CdrStreamEnumArrayMeta_ops[0]), NULL, 0);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumArrayMeta sample = { .e = { 1u, 3u, UINT32_MAX } };
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected[] = { SER_DHEADER (12u), SER32 (1u), SER32 (3u), SER32 (UINT32_MAX) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  os.m_index = 0;
  sample = (CdrStreamEnumArrayMeta) { .e = { 1u, 2u, 3u } };
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, write_enum_key_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMetaKey_ops, sizeof (CdrStreamEnumMetaKey_ops) / sizeof (CdrStreamEnumMetaKey_ops[0]), CdrStreamEnumMeta_keys, 1);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumMeta sample = { .e = 3u };
  bool ret = dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, (const char *) &sample, &desc);
  const uint8_t expected[] = { SER32 (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  dds_istream_t is;
  dds_ostream_t osk;
  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  ret = dds_stream_extract_key_from_data (&is, &osk, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  CU_ASSERT_MEMEQ_FATAL (osk.m_buffer, osk.m_index, expected, sizeof (expected));
  dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);

  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_extract_key_from_key (&is, &osk, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  CU_ASSERT_MEMEQ_FATAL (osk.m_buffer, osk.m_index, expected, sizeof (expected));
  dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);

  os.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, (const char *) &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

  dds_ostreamBE_t osbe;
  dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  sample.e = 3u;
  ret = dds_stream_write_keyBE (&osbe, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, (const char *) &sample, &desc);
  const uint8_t expected_be[] = { SER32BE (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, expected_be, sizeof (expected_be));

  osbe.x.m_index = 0;
  sample.e = 2u;
  ret = dds_stream_write_keyBE (&osbe, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, (const char *) &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

typedef bool (*check_key_sample_fn) (const void *sample);

static bool check_t47_key_sample (const void *sample)
{
  const CdrStreamKeySize_t47 *s = sample;
  return s->_d == 2;
}

static bool check_t48_key_sample (const void *sample)
{
  const CdrStreamKeySize_t48 *s = sample;
  return s->t1.s1._d == 1 && s->t1.s2 == 7;
}

static void assert_union_key_cdr (const dds_topic_descriptor_t *tdesc, const void *sample, const uint8_t *key_cdr, size_t key_cdr_size, const uint8_t *keyhash_cdr, size_t keyhash_cdr_size, check_key_sample_fn check_key_sample)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, tdesc);
  CU_ASSERT_FATAL (desc.flagset & DDS_TOPIC_KEY_UNION);
  CU_ASSERT_FATAL (desc.flagset & DDS_TOPIC_FIXED_KEY);
  CU_ASSERT_FATAL (desc.flagset & DDS_TOPIC_FIXED_KEY_XCDR2);

  ALIGNED_CDR_BUFFER (key_input, 16);
  ALIGNED_CDR_BUFFER (key_copy, 16);
  CU_ASSERT_FATAL (key_cdr_size <= sizeof (key_input.data));
  memcpy (key_input.data, key_cdr, key_cdr_size);
  const uint32_t key_cdr_size32 = (uint32_t) key_cdr_size;

  const enum dds_cdr_enc_version versions[] = { DDSI_RTPS_CDR_ENC_VERSION_1, DDSI_RTPS_CDR_ENC_VERSION_2 };
  for (uint32_t i = 0; i < sizeof (versions) / sizeof (versions[0]); i++)
  {
    const enum dds_cdr_enc_version version = versions[i];
    CU_ASSERT_EQ_FATAL (dds_stream_getsize_key (sample, &desc, version), key_cdr_size);

    dds_ostream_t osk;
    dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, version);
    bool ret = dds_stream_write_key (&osk, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, sample, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_MEMEQ_FATAL (osk.m_buffer, osk.m_index, key_cdr, key_cdr_size);

    memcpy (key_copy.data, key_cdr, key_cdr_size);
    uint32_t actual_size = 0;
    enum dds_stream_normalize_result nres = dds_stream_normalize (key_copy.data, key_cdr_size32, false, version, &desc, true, &actual_size);
    CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ_FATAL (actual_size, key_cdr_size);
    CU_ASSERT_MEMEQ_FATAL (key_copy.data, actual_size, key_cdr, key_cdr_size);

    dds_ostream_t osd;
    dds_ostream_init (&osd, &dds_cdrstream_default_allocator, 0, version);
    ret = dds_stream_write_sample (&osd, &dds_cdrstream_default_allocator, sample, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_FATAL (osd.m_index > key_cdr_size);

    dds_istream_t is;
    dds_istream_init_well_formed (&is, osd.m_index, osd.m_buffer, osd.m_xcdr_version);
    dds_ostream_t ose;
    dds_ostream_init (&ose, &dds_cdrstream_default_allocator, 0, version);
    ret = dds_stream_extract_key_from_data (&is, &ose, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (ose.m_buffer, ose.m_index, key_cdr, key_cdr_size);
    dds_ostream_fini (&ose, &dds_cdrstream_default_allocator);

    dds_istream_init_well_formed (&is, key_cdr_size32, key_input.data, version);
    dds_ostream_init (&ose, &dds_cdrstream_default_allocator, 0, version);
    dds_stream_extract_key_from_key (&is, &ose, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (ose.m_buffer, ose.m_index, key_cdr, key_cdr_size);
    dds_ostream_fini (&ose, &dds_cdrstream_default_allocator);

    dds_istream_init_well_formed (&is, key_cdr_size32, key_input.data, version);
    dds_ostreamBE_t osbe;
    dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, version);
    dds_stream_extract_keyBE_from_key (&is, &osbe, DDS_CDR_KEY_SERIALIZATION_KEYHASH, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, keyhash_cdr, keyhash_cdr_size);
    dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);

    void *key_sample = dds_alloc (desc.size);
    memset (key_sample, 0, desc.size);
    dds_istream_init_well_formed (&is, key_cdr_size32, key_input.data, version);
    dds_stream_read_key (&is, key_sample, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_FATAL (check_key_sample (key_sample));
    dds_free (key_sample);

    char strbuf[128];
    dds_istream_init_well_formed (&is, key_cdr_size32, key_input.data, version);
    dds_stream_print_key (&is, &desc, strbuf, sizeof (strbuf));
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);

    dds_ostream_fini (&osd, &dds_cdrstream_default_allocator);
    dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, union_discriminator_key_cdr)
{
  const CdrStreamKeySize_t47 t47 = { ._d = 2, ._u = { .u2 = 11 } };
  const uint8_t t47_key[] = { SER32 (2u) };
  const uint8_t t47_keyhash[] = { SER32BE (2u) };
  assert_union_key_cdr (&CdrStreamKeySize_t47_desc, &t47, t47_key, sizeof (t47_key), t47_keyhash, sizeof (t47_keyhash), check_t47_key_sample);

  const CdrStreamKeySize_t48 t48 = { .t1 = { .s1 = { ._d = 1, ._u = { .u1 = 99 } }, .s2 = 7 } };
  const uint8_t t48_key[] = { SER32 (1u), 7 };
  const uint8_t t48_keyhash[] = { SER32BE (1u), 7 };
  assert_union_key_cdr (&CdrStreamKeySize_t48_desc, &t48, t48_key, sizeof (t48_key), t48_keyhash, sizeof (t48_keyhash), check_t48_key_sample);
}

CU_TheoryDataPoints (ddsc_cdrstream, reused_discriminator_only_key) = {
  CU_DataPoints (uint32_t, XCDR1, XCDR2)
};

CU_Theory ((uint32_t version), ddsc_cdrstream, reused_discriminator_only_key)
{
  const struct dds_cdrstream_allocator *a = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamSkipDefault_reused_key_choices_desc), DDS_RETCODE_OK);
  CdrStreamSkipDefault_reused_key_choices src = { .first._d = 1, .second._d = 1 };
  CdrStreamSkipDefault_reused_key_choices dst = { .first._u.number = 37, .untouched = 91 };
  memset (dst.second._u.bytes, 37, sizeof (dst.second._u.bytes));
  dds_ostream_t os;
  dds_ostream_init (&os, a, 0, version);
  CU_ASSERT_FATAL (dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, (const char *) &src, &desc));

  dds_istream_t is;
  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, version);
  dds_stream_read_key (&is, (char *) &dst, a, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, os.m_index);
  CU_ASSERT_EQ_FATAL (dst.first._d, 1);
  CU_ASSERT_EQ_FATAL (dst.second._d, 1);
  CU_ASSERT_FATAL (dst.first._u.label == NULL);
  CU_ASSERT_FATAL (dst.second._u.fields.s2 == NULL);
  CU_ASSERT_FATAL (dst.second._u.fields.s4 == NULL);
  CU_ASSERT_EQ (dst.untouched, 91);

  /* Reading the same discriminator again preserves the non-key arm. */
  char *label = dds_string_dup ("label"), *field = dds_string_dup ("field");
  dst.first._u.label = label;
  dst.second._u.fields.s2 = field;
  is.m_index = 0;
  dds_stream_read_key (&is, (char *) &dst, a, &desc);
  CU_ASSERT_FATAL (dst.first._u.label == label);
  CU_ASSERT_FATAL (dst.second._u.fields.s2 == field);

  /* Switching back releases the old arms and initializes the new ones. */
  src.first._d = src.second._d = 0;
  os.m_index = 0;
  CU_ASSERT_FATAL (dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, a, (const char *) &src, &desc));
  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, version);
  dds_stream_read_key (&is, (char *) &dst, a, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, os.m_index);
  CU_ASSERT_EQ_FATAL (dst.first._d, 0);
  CU_ASSERT_EQ_FATAL (dst.second._d, 0);
  CU_ASSERT_EQ (dst.first._u.number, 0u);
  CU_ASSERT_EQ (dst.second._u.bytes[sizeof (dst.second._u.bytes) - 1], 0);
  CU_ASSERT_EQ (dst.untouched, 91);
  dds_stream_free_sample (&dst, a, desc.ops.ops);
  dds_ostream_fini (&os, a);
  dds_cdrstream_desc_fini (&desc, a);
}

CU_Test (ddsc_cdrstream, bitmask_union_key_byte_order)
{
  const CdrStreamKeyFlags_narrow_discriminators sample = {
    .u8 = { ._d = CdrStreamKeyFlags_bit7, ._u.value = 0xa5 },
    .u16 = { ._d = CdrStreamKeyFlags_bit9, ._u.value = 0xb6 },
    .u32 = { ._d = CdrStreamKeyFlags_bit24, ._u.value = 0xc7 }
  };
  const uint8_t expected[] = { 0x80, 0xa5, 0x02, 0x00, 0xb6, 0, 0, 0, 0x01, 0x00, 0x00, 0x00, 0xc7 };
  const struct dds_cdrstream_allocator *alloc = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeyFlags_narrow_discriminators_desc), DDS_RETCODE_OK);
  dds_ostreamBE_t os;
  dds_ostreamBE_init (&os, alloc, 0, XCDR2);
  CU_ASSERT_FATAL (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, alloc, (const char *) &sample, &desc));
  CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, expected, sizeof (expected));
  os.x.m_index = 0;
  CU_ASSERT_FATAL (dds_stream_write_keyBE (&os, DDS_CDR_KEY_SERIALIZATION_KEYHASH, alloc, (const char *) &sample, &desc));
  CU_ASSERT_MEMEQ (os.x.m_buffer, os.x.m_index, expected, sizeof (expected));
  dds_ostreamBE_fini (&os, alloc);
  dds_cdrstream_desc_fini (&desc, alloc);
}

CU_Test (ddsc_cdrstream, extract_enum_key_default_metadata)
{
  const ALIGNED_CDR_BUFFER_INIT (appendable_default_key_cdr, SER_DHEADER (0u));
  const ALIGNED_CDR_BUFFER_INIT (mutable_default_key_cdr, SER_DHEADER (0u));
  struct test_cdr_data {
    const uint8_t *data;
    size_t size;
  };
  const struct {
    const uint32_t *ops;
    const dds_key_descriptor_t *keys;
    struct test_cdr_data cdr;
    struct test_cdr_data expected;
    struct test_cdr_data expected_be;
    size_t nops;
  } tests[] = {
    {
      .ops = CdrStreamEnumAppendableDefaultMetaKey_ops,
      .keys = CdrStreamEnumAppendableDefaultMetaKey_keys,
      .cdr = { appendable_default_key_cdr.data, sizeof (appendable_default_key_cdr.data) },
      .expected = { (const uint8_t[]) { SER_DHEADER (4u), SER32 (3u) }, 8u },
      .expected_be = { (const uint8_t[]) { SER_DHEADERBE (4u), SER32BE (3u) }, 8u },
      .nops = sizeof (CdrStreamEnumAppendableDefaultMetaKey_ops) / sizeof (CdrStreamEnumAppendableDefaultMetaKey_ops[0])
    },
    {
      .ops = CdrStreamEnumMutableDefaultMetaKey_ops,
      .keys = CdrStreamEnumMutableDefaultMetaKey_keys,
      .cdr = { mutable_default_key_cdr.data, sizeof (mutable_default_key_cdr.data) },
      .expected = { (const uint8_t[]) { SER_DHEADER (8u), SER_EMHEADER (0, 2, 7), SER32 (3u) }, 12u },
      .expected_be = { (const uint8_t[]) { SER_DHEADERBE (8u), SER32BE ((2u << 28) | 7u), SER32BE (3u) }, 12u },
      .nops = sizeof (CdrStreamEnumMutableDefaultMetaKey_ops) / sizeof (CdrStreamEnumMutableDefaultMetaKey_ops[0])
    }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    struct dds_cdrstream_desc desc;
    const uint32_t cdrsize = (uint32_t) tests[i].cdr.size;
    dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, tests[i].ops, (uint32_t) tests[i].nops, tests[i].keys, 1);
    CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

    dds_istream_t is;
    dds_ostream_t os;
    dds_istream_init_well_formed (&is, cdrsize, tests[i].cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
    dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    bool ret = dds_stream_extract_key_from_data (&is, &os, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, tests[i].expected.data, tests[i].expected.size);
    dds_ostream_fini (&os, &dds_cdrstream_default_allocator);

    dds_ostreamBE_t osbe;
    dds_istream_init_well_formed (&is, cdrsize, tests[i].cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
    dds_ostreamBE_init (&osbe, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    ret = dds_stream_extract_keyBE_from_data (&is, &osbe, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (osbe.x.m_buffer, osbe.x.m_index, tests[i].expected_be.data, tests[i].expected_be.size);
    dds_ostreamBE_fini (&osbe, &dds_cdrstream_default_allocator);

    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}

CU_Test (ddsc_cdrstream, write_enum_union_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionAppendableDefaultMeta_ops, sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops) / sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops[0]), NULL, 0);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);

  CdrStreamEnumUnionDefaultMeta sample = { .d = 3u, .u = { .e = 3u } };
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  const uint8_t expected[] = { SER_DHEADER (8u), SER32 (3u), SER32 (3u) };
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected, sizeof (expected));

  os.m_index = 0;
  sample = (CdrStreamEnumUnionDefaultMeta) { .d = 2u, .u = { .e = 3u } };
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  os.m_index = 0;
  sample = (CdrStreamEnumUnionDefaultMeta) { .d = 3u, .u = { .e = 2u } };
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (!ret);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, mutable_union_value_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionMutableDefaultMeta_ops, sizeof (CdrStreamEnumUnionMutableDefaultMeta_ops) / sizeof (CdrStreamEnumUnionMutableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamEnumUnionMutableDefaultMeta_ops),
      DDS_DATA_REPRESENTATION_FLAG_XCDR1 | DDS_DATA_REPRESENTATION_FLAG_XCDR2);
  CU_ASSERT_FATAL (dds_stream_data_types (CdrStreamEnumUnionMutableDefaultMeta_ops) & DDS_DATA_TYPE_DEFAULTS_TO_XCDR2);
  enum dds_cdr_type_extensibility ext;
  CU_ASSERT_FATAL (dds_stream_extensibility (CdrStreamEnumUnionMutableDefaultMeta_ops, &ext));
  CU_ASSERT_EQ_FATAL (ext, DDS_CDR_TYPE_EXT_MUTABLE);

  CdrStreamEnumUnionDefaultMeta sample = { .d = 3u, .u = { .e = 3u } };
  const uint8_t expected_xcdr2[] = {
    SER_DHEADER (24u),
    SER32 (0xc0000000u), SER32 (4u), SER32 (3u),
    SER32 (0x4000007bu), SER32 (4u), SER32 (3u)
  };
  const uint8_t expected_xcdr1[] = {
    SER16 (DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_EXTENDED), SER16 (DDS_XCDR1_PL_SHORT_PID_EXT_LEN), SER32 (DDS_XCDR1_PL_LONG_FLAG_MU), SER32 (4u), SER32 (3u),
    SER16 (DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_EXTENDED), SER16 (DDS_XCDR1_PL_SHORT_PID_EXT_LEN), SER32 (123u), SER32 (4u), SER32 (3u),
    SER16 (DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_LIST_END), SER16 (0u)
  };

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected_xcdr2, sizeof (expected_xcdr2));

  ALIGNED_CDR_BUFFER (cdr_xcdr2, sizeof (expected_xcdr2));
  memcpy (cdr_xcdr2.data, expected_xcdr2, sizeof (cdr_xcdr2.data));
  uint32_t actual_size = 0;
  enum dds_stream_normalize_result nres = dds_stream_normalize (cdr_xcdr2.data, sizeof (cdr_xcdr2.data), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr_xcdr2.data));

  CdrStreamEnumUnionDefaultMeta sample_rd = { .d = 1u, .u = { .e = 99u } };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr_xcdr2.data), cdr_xcdr2.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr_xcdr2.data));
  CU_ASSERT_EQ_FATAL (sample_rd.d, 3u);
  CU_ASSERT_EQ_FATAL (sample_rd.u.e, 3u);

  char strbuf[64];
  dds_istream_init_well_formed (&is, sizeof (cdr_xcdr2.data), cdr_xcdr2.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_print_sample (&is, &desc, strbuf, sizeof (strbuf));
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr_xcdr2.data));
  CU_ASSERT_FATAL (strcmp (strbuf, "{3:3}") == 0);

  ALIGNED_CDR_BUFFER_INIT (absent_xcdr2, SER_DHEADER (12u), SER32 (0xc0000000u), SER32 (4u), SER32 (3u));
  actual_size = 0;
  nres = dds_stream_normalize (absent_xcdr2.data, sizeof (absent_xcdr2.data), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (absent_xcdr2.data));

  sample_rd = (CdrStreamEnumUnionDefaultMeta) { .d = 1u, .u = { .e = 99u } };
  dds_istream_init_well_formed (&is, sizeof (absent_xcdr2.data), absent_xcdr2.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (absent_xcdr2.data));
  CU_ASSERT_EQ_FATAL (sample_rd.d, 3u);
  CU_ASSERT_EQ_FATAL (sample_rd.u.e, 3u);

  os.m_index = 0;
  os.m_xcdr_version = DDSI_RTPS_CDR_ENC_VERSION_1;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected_xcdr1, sizeof (expected_xcdr1));

  ALIGNED_CDR_BUFFER (cdr_xcdr1, sizeof (expected_xcdr1));
  memcpy (cdr_xcdr1.data, expected_xcdr1, sizeof (cdr_xcdr1.data));
  actual_size = 0;
  nres = dds_stream_normalize (cdr_xcdr1.data, sizeof (cdr_xcdr1.data), false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr_xcdr1.data));

  sample_rd = (CdrStreamEnumUnionDefaultMeta) { .d = 1u, .u = { .e = 99u } };
  dds_istream_init_well_formed (&is, sizeof (cdr_xcdr1.data), cdr_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr_xcdr1.data));
  CU_ASSERT_EQ_FATAL (sample_rd.d, 3u);
  CU_ASSERT_EQ_FATAL (sample_rd.u.e, 3u);

  dds_istream_init_well_formed (&is, sizeof (cdr_xcdr1.data), cdr_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_print_sample (&is, &desc, strbuf, sizeof (strbuf));
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr_xcdr1.data));
  CU_ASSERT_FATAL (strcmp (strbuf, "{3:3}") == 0);

  ALIGNED_CDR_BUFFER_INIT (absent_xcdr1,
    SER16 (DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_EXTENDED), SER16 (DDS_XCDR1_PL_SHORT_PID_EXT_LEN), SER32 (DDS_XCDR1_PL_LONG_FLAG_MU), SER32 (4u), SER32 (3u),
    SER16 (DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_LIST_END), SER16 (0u)
  );
  actual_size = 0;
  nres = dds_stream_normalize (absent_xcdr1.data, sizeof (absent_xcdr1.data), false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (absent_xcdr1.data));

  sample_rd = (CdrStreamEnumUnionDefaultMeta) { .d = 1u, .u = { .e = 99u } };
  dds_istream_init_well_formed (&is, sizeof (absent_xcdr1.data), absent_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (absent_xcdr1.data));
  CU_ASSERT_EQ_FATAL (sample_rd.d, 3u);
  CU_ASSERT_EQ_FATAL (sample_rd.u.e, 3u);

  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, extract_key_skips_mutable_union)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamMutableUnionKeySkipMeta), dds_alignof (CdrStreamMutableUnionKeySkipMeta), 0, CdrStreamMutableUnionKeySkipMeta_ops, sizeof (CdrStreamMutableUnionKeySkipMeta_ops) / sizeof (CdrStreamMutableUnionKeySkipMeta_ops[0]), CdrStreamMutableUnionKeySkipMeta_keys, 1);

  const CdrStreamMutableUnionKeySkipMeta sample = { .k = 42u, .u = { .d = 3u, .u = { .e = 3u } } };
  const uint8_t expected_key[] = { SER32 (42u) };
  for (uint32_t version = DDSI_RTPS_CDR_ENC_VERSION_1; version <= DDSI_RTPS_CDR_ENC_VERSION_2; version++)
  {
    dds_ostream_t os;
    dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, version);
    bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc);
    CU_ASSERT_FATAL (ret);

    dds_istream_t is;
    dds_ostream_t osk;
    dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, version);
    dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, version);
    ret = dds_stream_extract_key_from_data (&is, &osk, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_FATAL (ret);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    CU_ASSERT_MEMEQ_FATAL (osk.m_buffer, osk.m_index, expected_key, sizeof (expected_key));
    dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);

    dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, mutable_union_key_struct_type_widening)
{
  struct dds_cdrstream_desc desc_wr, desc_rd;
  dds_cdrstream_desc_init_with_nops (&desc_wr, &dds_cdrstream_default_allocator, sizeof (CdrStreamMutableStructUnionKeyMeta), dds_alignof (CdrStreamMutableStructUnionKeyMeta), 0,
      CdrStreamMutableStructUnionKeyMeta_writer_ops, sizeof (CdrStreamMutableStructUnionKeyMeta_writer_ops) / sizeof (CdrStreamMutableStructUnionKeyMeta_writer_ops[0]),
      CdrStreamMutableStructUnionKeyMeta_writer_keys, 1);
  dds_cdrstream_desc_init_with_nops (&desc_rd, &dds_cdrstream_default_allocator, sizeof (CdrStreamMutableStructUnionKeyMeta), dds_alignof (CdrStreamMutableStructUnionKeyMeta), 0,
      CdrStreamMutableStructUnionKeyMeta_reader_ops, sizeof (CdrStreamMutableStructUnionKeyMeta_reader_ops) / sizeof (CdrStreamMutableStructUnionKeyMeta_reader_ops[0]),
      CdrStreamMutableStructUnionKeyMeta_reader_keys, 1);

  const CdrStreamMutableStructUnionKeyMeta sample = { .x1 = { .d = 1u, .u = { .i16 = 1234 } } };
  const uint8_t expected_data[] = {
    SER_DHEADER (34u),
    SER32 (0x40000000u), SER32 (26u),
    SER_DHEADER (22u),
    SER32 (0xc0000000u), SER32 (1u), 0x01u, 0x00u, 0x00u, 0x00u,
    SER32 (0x40000001u), SER32 (2u), SER16 (1234u)
  };

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  bool ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc_wr);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, expected_data, sizeof (expected_data));

  ALIGNED_CDR_BUFFER (cdr_xcdr2, sizeof (expected_data));
  memcpy (cdr_xcdr2.data, os.m_buffer, os.m_index);
  uint32_t actual_size = 0;
  enum dds_stream_normalize_result nres = dds_stream_normalize (cdr_xcdr2.data, os.m_index, false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc_rd, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, os.m_index);

  ALIGNED_CDR_BUFFER (cdr_xcdr2_padded, sizeof (expected_data) + 2u) = { 0 };
  memcpy (cdr_xcdr2_padded.data, os.m_buffer, os.m_index);
  actual_size = 0;
  nres = dds_stream_normalize (cdr_xcdr2_padded.data, sizeof (cdr_xcdr2_padded.data), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc_rd, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, os.m_index);

  CdrStreamMutableStructUnionKeyMeta sample_rd = { 0 };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, actual_size, cdr_xcdr2.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc_rd);
  CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
  CU_ASSERT_EQ_FATAL (sample_rd.x1.d, 1u);
  CU_ASSERT_EQ_FATAL (sample_rd.x1.u.i16, 1234);

  dds_ostream_t osk;
  dds_istream_init_well_formed (&is, actual_size, cdr_xcdr2.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  ret = dds_stream_extract_key_from_data (&is, &osk, &dds_cdrstream_default_allocator, &desc_rd);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  const uint8_t expected_key[] = {
    SER_DHEADER (21u),
    SER32 (0x40000000u), SER32 (13u),
    SER_DHEADER (9u),
    SER32 (0xc0000000u), SER32 (1u), 0x01u
  };
  CU_ASSERT_MEMEQ_FATAL (osk.m_buffer, osk.m_index, expected_key, sizeof (expected_key));
  dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);

  os.m_index = 0;
  os.m_xcdr_version = DDSI_RTPS_CDR_ENC_VERSION_1;
  ret = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc_wr);
  CU_ASSERT_FATAL (ret);
  ALIGNED_CDR_BUFFER (cdr_xcdr1, 128);
  CU_ASSERT_FATAL (os.m_index <= sizeof (cdr_xcdr1.data));
  memcpy (cdr_xcdr1.data, os.m_buffer, os.m_index);
  actual_size = 0;
  nres = dds_stream_normalize (cdr_xcdr1.data, os.m_index, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc_rd, false, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, os.m_index);

  sample_rd = (CdrStreamMutableStructUnionKeyMeta) { 0 };
  dds_istream_init_well_formed (&is, actual_size, cdr_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc_rd);
  CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
  CU_ASSERT_EQ_FATAL (sample_rd.x1.d, 1u);
  CU_ASSERT_EQ_FATAL (sample_rd.x1.u.i16, 1234);

  dds_istream_init_well_formed (&is, actual_size, cdr_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_1);
  ret = dds_stream_extract_key_from_data (&is, &osk, &dds_cdrstream_default_allocator, &desc_rd);
  CU_ASSERT_FATAL (ret);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  ALIGNED_CDR_BUFFER (key_xcdr1, 128);
  CU_ASSERT_FATAL (osk.m_index <= sizeof (key_xcdr1.data));
  memcpy (key_xcdr1.data, osk.m_buffer, osk.m_index);
  actual_size = 0;
  nres = dds_stream_normalize (key_xcdr1.data, osk.m_index, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc_rd, true, &actual_size);
  CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, osk.m_index);
  CdrStreamMutableStructUnionKeyMeta key_sample = { 0 };
  dds_istream_init_well_formed (&is, actual_size, key_xcdr1.data, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_read_key (&is, (char *) &key_sample, &dds_cdrstream_default_allocator, &desc_rd);
  CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
  CU_ASSERT_EQ_FATAL (key_sample.x1.d, 1u);

  dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);
  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc_rd, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc_wr, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, read_appendable_enum_default_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumAppendableDefaultMeta), dds_alignof (CdrStreamEnumAppendableDefaultMeta), 0, CdrStreamEnumAppendableDefaultMeta_ops, sizeof (CdrStreamEnumAppendableDefaultMeta_ops) / sizeof (CdrStreamEnumAppendableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t cdr[] = { 4u, 11u };
  CdrStreamEnumAppendableDefaultMeta sample = { .a = 0xaaau, .e = 99u };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (sample.a, 11u);
  CU_ASSERT_EQ_FATAL (sample.e, 3u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, read_appendable_enum_array_default_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumArrayMeta), dds_alignof (CdrStreamEnumArrayMeta), 0, CdrStreamEnumArrayAppendableDefaultMeta_ops, sizeof (CdrStreamEnumArrayAppendableDefaultMeta_ops) / sizeof (CdrStreamEnumArrayAppendableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t cdr[] = { 0u };
  CdrStreamEnumArrayMeta sample = { .e = { 99u, 99u, 99u } };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (sample.e[0], 3u);
  CU_ASSERT_EQ_FATAL (sample.e[1], 3u);
  CU_ASSERT_EQ_FATAL (sample.e[2], 3u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, read_mutable_enum_default_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumMeta), dds_alignof (CdrStreamEnumMeta), 0, CdrStreamEnumMutableDefaultMeta_ops, sizeof (CdrStreamEnumMutableDefaultMeta_ops) / sizeof (CdrStreamEnumMutableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t cdr[] = { 0u };
  CdrStreamEnumMeta sample = { .e = 99u };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (sample.e, 3u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, read_appendable_enum_union_default_metadata)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionAppendableDefaultMeta_ops, sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops) / sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t cdr[] = { 0u };
  CdrStreamEnumUnionDefaultMeta sample = { .d = 1u, .u = { .e = 99u } };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (sample.d, 3u);
  CU_ASSERT_EQ_FATAL (sample.u.e, 3u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, union_discriminator_use_default_data_representations)
{
  const uint32_t xcdr12 = DDS_DATA_REPRESENTATION_FLAG_XCDR1 | DDS_DATA_REPRESENTATION_FLAG_XCDR2;
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamEnumUnionFinalDiscUseDefaultMeta_ops), xcdr12);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamFinalStructUnionLastDiscUseDefaultMeta_ops), xcdr12);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamFinalStructUnionThenMemberDiscUseDefaultMeta_ops), 0u);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamEnumUnionAppendableDefaultMeta_ops), xcdr12);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamAppendableStructUnionLastDiscUseDefaultMeta_ops), xcdr12);
  CU_ASSERT_EQ_FATAL (dds_stream_supported_data_representations (CdrStreamAppendableStructUnionThenMemberDiscUseDefaultMeta_ops), 0u);
}

CU_Test (ddsc_cdrstream, normalize_read_union_discriminator_use_default)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionAppendableDefaultMeta_ops, sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops) / sizeof (CdrStreamEnumUnionAppendableDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t cdr[] = { 8u, 2u, 1u };
  uint32_t actual_size = 0;
  enum dds_stream_normalize_result ret = dds_stream_normalize (cdr, sizeof (cdr), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (cdr[1], 3u);
  CU_ASSERT_EQ_FATAL (cdr[2], 1u);

  CdrStreamEnumUnionDefaultMeta sample = { .d = 1u, .u = { .e = 99u } };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr));
  CU_ASSERT_EQ_FATAL (sample.d, 3u);
  CU_ASSERT_EQ_FATAL (sample.u.e, 1u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);

  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionFinalDiscUseDefaultMeta_ops, sizeof (CdrStreamEnumUnionFinalDiscUseDefaultMeta_ops) / sizeof (CdrStreamEnumUnionFinalDiscUseDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  uint32_t final_cdr[] = { 2u, 1u };
  actual_size = 0;
  ret = dds_stream_normalize (final_cdr, sizeof (final_cdr), false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (final_cdr));
  CU_ASSERT_EQ_FATAL (final_cdr[0], 3u);
  CU_ASSERT_EQ_FATAL (final_cdr[1], 1u);

  sample = (CdrStreamEnumUnionDefaultMeta) { .d = 1u, .u = { .e = 99u } };
  dds_istream_init_well_formed (&is, sizeof (final_cdr), final_cdr, DDSI_RTPS_CDR_ENC_VERSION_1);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (final_cdr));
  CU_ASSERT_EQ_FATAL (sample.d, 3u);
  CU_ASSERT_EQ_FATAL (sample.u.e, 1u);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, normalize_read_union_negative_enum_discriminator_use_default)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator, sizeof (CdrStreamEnumUnionDefaultMeta), dds_alignof (CdrStreamEnumUnionDefaultMeta), 0, CdrStreamEnumUnionAppendableNegativeDefaultMeta_ops, sizeof (CdrStreamEnumUnionAppendableNegativeDefaultMeta_ops) / sizeof (CdrStreamEnumUnionAppendableNegativeDefaultMeta_ops[0]), NULL, 0);
  CU_ASSERT_FATAL (desc.member_ids.has_special_defaults != 0);

  ALIGNED_CDR_BUFFER_INIT (cdr, SER_DHEADER (2u), 0x00u, 0x00u);
  uint32_t actual_size = 0;
  enum dds_stream_normalize_result ret = dds_stream_normalize (cdr.data, sizeof (cdr.data), false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &actual_size);
  CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_SUCCESS);
  CU_ASSERT_EQ_FATAL (actual_size, sizeof (cdr.data));
  CU_ASSERT_EQ_FATAL (cdr.data[4], 0xffu);
  CU_ASSERT_EQ_FATAL (cdr.data[5], 0xffu);

  CdrStreamEnumUnionDefaultMeta sample = { .d = 1u, .u = { .e = 99u } };
  dds_istream_t is;
  dds_istream_init_well_formed (&is, sizeof (cdr.data), cdr.data, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);

  CU_ASSERT_EQ_FATAL (is.m_index, sizeof (cdr.data));
  CU_ASSERT_EQ_FATAL (sample.d, UINT32_MAX);
  CU_ASSERT_EQ_FATAL (sample.u.e, UINT32_MAX);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

#define D(n) (&CdrStreamChecking_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_sequence_alloc)
{
  // Need to verify that stream_normalize cleans up the booleans
  const struct {
    const dds_topic_descriptor_t *desc;
    const char *description;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { D(t9), "seq/bstring", CDR(32,3, STR('a','b','c'), STR('d','e','f'), STR('g','h','i')) },
    { D(t10), "seq/struct-w-bstring", CDR(32,3, STR('a','b','c'), STR('d','e','f'), STR('g','h','i')) },
    { D(t11), "seq/union-w-bstring", CDR(32,3, 8,0,8,0,8,0) },
    { D(t12), "seq/union-w-array", CDR(32,3, 8,0,8,0,8,0) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test for desc %s: %s\n", tests[i].desc->m_typename, tests[i].description);

    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, tests[i].desc);
    assert (desc.ops.ops);

    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    uint32_t act_size;
    enum dds_stream_normalize_result ret = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &act_size);
    CU_ASSERT_EQ_FATAL (ret, DDS_STREAM_NORMALIZE_ERROR);
    ddsrt_free (cdr);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}
#undef D


static jmp_buf sequence_alloc_jmp;
static size_t sequence_alloc_size;

static void *record_sequence_malloc (size_t size)
{
  sequence_alloc_size = size;
  longjmp (sequence_alloc_jmp, 1);
  return NULL;
}

static void *record_sequence_realloc (void *ptr, size_t size)
{
  (void) ptr;
  return record_sequence_malloc (size);
}

static void record_sequence_free (void *ptr)
{
  (void) ptr;
}

CU_Test (ddsc_cdrstream, sequence_allocation_size_does_not_wrap)
{
  if (sizeof (size_t) <= sizeof (uint32_t))
    return;

  // Exit from the allocator callback so this checks the requested size
  // without constructing or allocating a multi-gigabyte sample.
  const struct dds_cdrstream_allocator allocator = {
    .malloc = record_sequence_malloc,
    .realloc = record_sequence_realloc,
    .free = record_sequence_free
  };
  const uint32_t num = UINT32_MAX / (uint32_t) sizeof (wchar_t *) + 1;
  const uint32_t cdr[] = { num };
  CdrStreamWstring_t4 sample = { 0 };
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamWstring_t4_desc);

  sequence_alloc_size = 0;
  if (setjmp (sequence_alloc_jmp) == 0)
  {
    dds_istream_t is;
    dds_istream_init_well_formed (&is, sizeof (cdr), cdr, DDSI_RTPS_CDR_ENC_VERSION_1);
    dds_stream_read_sample (&is, &sample, &allocator, &desc);
    CU_FAIL_FATAL ("sequence allocation was not attempted");
  }
  CU_ASSERT_EQ (sequence_alloc_size, (size_t) num * sizeof (wchar_t *));

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}


CU_Test (ddsc_cdrstream, truncate_complex_sequence_to_buffer_capacity)
{
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &TestIdl_MsgRecursive_desc), DDS_RETCODE_OK);
  TestIdl_SubMsgRecursive children[] = {
    { .submsg_field1 = 1, .submsg_field3 = 2 }, { .submsg_field1 = 9, .submsg_field3 = 10 }
  };
  TestIdl_SubMsgRecursive elements[] = {
    { .submsg_field1 = 3, .submsg_field2 = { ._maximum = 1, ._length = 1, ._buffer = children }, .submsg_field3 = 4 },
    { .submsg_field1 = 5, .submsg_field2 = { ._maximum = 2, ._length = 2, ._buffer = children }, .submsg_field3 = 6 }
  };
  const TestIdl_MsgRecursive sample = {
    .msg_field2 = { .submsg_field2 = { ._maximum = 2, ._length = 2, ._buffer = elements }, .submsg_field3 = 7 },
    .msg_field3 = 8
  };

  for (uint32_t version = XCDR1; version <= XCDR2; version++)
  {
    dds_ostream_t os;
    dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, version);
    CU_ASSERT_FATAL (dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &sample, &desc));

    // Only the first slot is offered to the reader. The second is a guard.
    TestIdl_SubMsgRecursive slots[2] = { 0 };
    TestIdl_MsgRecursive result = {
      .msg_field2.submsg_field2 = { ._maximum = 1, ._buffer = slots, ._release = false }
    };
    dds_istream_t is;
    dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, version);
    dds_stream_read_sample (&is, &result, &dds_cdrstream_default_allocator, &desc);

    CU_ASSERT_EQ_FATAL (result.msg_field2.submsg_field2._buffer, &slots[0]);
    CU_ASSERT_EQ_FATAL (result.msg_field2.submsg_field2._maximum, 1);
    CU_ASSERT_EQ_FATAL (result.msg_field2.submsg_field2._length, 1);
    CU_ASSERT_FATAL (!result.msg_field2.submsg_field2._release);
    CU_ASSERT_FATAL (sample_equal_recursive_field2 (&slots[0], &elements[0]));
    CU_ASSERT_EQ_FATAL (slots[1].submsg_field1, 0);
    CU_ASSERT_EQ_FATAL (slots[1].submsg_field3, 0);
    CU_ASSERT_EQ_FATAL (result.msg_field2.submsg_field3, sample.msg_field2.submsg_field3);
    CU_ASSERT_EQ_FATAL (result.msg_field3, sample.msg_field3);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);

    dds_stream_free_sample (&result, &dds_cdrstream_default_allocator, desc.ops.ops);
    dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}


CU_Test (ddsc_cdrstream, truncate_key_sequence_to_buffer_capacity)
{
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamKeySize_t33_desc), DDS_RETCODE_OK);
  // Only member a of each element is present in the serialized key.
  CdrStreamKeySize_nested33 elements[] = { { .a = 1, .b = 2 }, { .a = 3, .b = 4 } };
  const CdrStreamKeySize_t33 sample = { .a = { ._maximum = 2, ._length = 2, ._buffer = elements } };

  for (uint32_t version = XCDR1; version <= XCDR2; version++)
  {
    dds_ostream_t os;
    dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, version);
    CU_ASSERT_FATAL (dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE,
      &dds_cdrstream_default_allocator, (const char *) &sample, &desc));

    CdrStreamKeySize_nested33 slots[2] = { 0 };
    CdrStreamKeySize_t33 result = { .a = { ._maximum = 1, ._buffer = slots, ._release = false } };
    dds_istream_t is;
    dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, version);
    dds_stream_read_key (&is, (char *) &result, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT_EQ_FATAL (result.a._buffer, &slots[0]);
    CU_ASSERT_EQ_FATAL (result.a._length, 1);
    CU_ASSERT_EQ_FATAL (slots[0].a, elements[0].a);
    CU_ASSERT_EQ_FATAL (slots[0].b, 0);
    CU_ASSERT_EQ_FATAL (slots[1].a, 0);
    CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
    dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}


struct test_cdr_params {
  const dds_topic_descriptor_t *desc;
  bool (*eq) (const void *a, const void *b);
  bool (*eq_key) (const void *a, const void *b);
  const void *data;
  bool input_valid;
  bool input_key_valid;
  bool do_write;
  bool xcdr_valid;
  bool xcdr_key_valid;
  uint32_t xcdr_version;
  uint32_t cdrsize;
  const uint8_t *cdr;
  uint32_t cdrsize_key;
  const uint8_t *cdr_key;
};

static void test_cdr (const struct test_cdr_params *test)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, test->desc);
  assert (desc.ops.ops);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, test->cdrsize, test->xcdr_version);
  if (test->do_write)
  {
    const bool wok = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, test->data, &desc);
    CU_ASSERT_EQ (wok, test->input_valid);
    if (!test->input_valid)
      goto done;
    CU_ASSERT_MEMEQ (os.m_buffer, os.m_index, test->cdr, test->cdrsize);
  }
  else
  {
    memcpy (os.m_buffer, test->cdr, test->cdrsize);
    os.m_index = test->cdrsize;
  }

  uint32_t act_size;
  const enum dds_stream_normalize_result norm_res = dds_stream_normalize (os.m_buffer, test->cdrsize, false, test->xcdr_version, &desc, false, &act_size);
  const bool nok = norm_res == DDS_STREAM_NORMALIZE_SUCCESS;
  CU_ASSERT_EQ (test->xcdr_valid, nok);
  if (!nok)
    goto done;
  CU_ASSERT_MEMEQ (os.m_buffer, act_size, test->cdr, test->cdrsize); // nothing should've changed

  dds_istream_t is;
  if (desc.keys.nkeys > 0)
  {
    dds_ostream_t osk;
    dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
    dds_ostream_init (&osk, &dds_cdrstream_default_allocator, 0, test->xcdr_version);
    const bool kok = dds_stream_extract_key_from_data (&is, &osk, &dds_cdrstream_default_allocator, &desc);
    CU_ASSERT (kok);
    // key is a 32-bit int at the end, so need to consume all input and result must match tail of expected CDR
    CU_ASSERT_EQ (is.m_index, os.m_index);
    CU_ASSERT_MEMEQ (osk.m_buffer, osk.m_index, test->cdr + test->cdrsize - 4, 4);
    dds_ostream_fini (&osk, &dds_cdrstream_default_allocator);
  }

  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  void *data = dds_alloc (desc.size);
  dds_stream_read_sample (&is, data, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ (is.m_index, is.m_size);
  CU_ASSERT_NEQ (test->eq (test->data, data), 0);
  dds_stream_free_sample (data, &dds_cdrstream_default_allocator, desc.ops.ops);
  dds_free (data);

  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  char strbuf[1024];
  dds_stream_print_sample (&is, &desc, strbuf, sizeof (strbuf));
  tprintf ("print: %s\n", strbuf);

done:
  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

static void test_cdr_key (const struct test_cdr_params *test)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, test->desc);
  assert (desc.ops.ops);

  dds_ostream_t os;
  dds_ostream_init (&os, &dds_cdrstream_default_allocator, test->cdrsize, test->xcdr_version);
  if (test->do_write)
  {
    const bool wok = dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, test->data, &desc);
    CU_ASSERT_EQ (wok, test->input_key_valid);
    if (!test->input_key_valid)
      goto done;
    CU_ASSERT_MEMEQ (os.m_buffer, os.m_index, test->cdr_key, test->cdrsize_key);
  }
  else
  {
    memcpy (os.m_buffer, test->cdr, test->cdrsize);
    os.m_index = test->cdrsize;
  }

  uint32_t act_size;
  const enum dds_stream_normalize_result norm_res = dds_stream_normalize (os.m_buffer, test->cdrsize_key, false, test->xcdr_version, &desc, true, &act_size);
  const bool nok = norm_res == DDS_STREAM_NORMALIZE_SUCCESS;
  CU_ASSERT_EQ (test->xcdr_key_valid, nok);
  if (!nok)
    goto done;
  CU_ASSERT_MEMEQ (os.m_buffer, act_size, test->cdr_key, test->cdrsize_key); // nothing should've changed

  dds_istream_t is;
  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  void *data = dds_alloc (desc.size);
  dds_stream_read_key (&is, data, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ (is.m_index, is.m_size);
  CU_ASSERT_NEQ (test->eq_key (test->data, data), 0);
  dds_stream_free_sample (data, &dds_cdrstream_default_allocator, desc.ops.ops);
  dds_free (data);

  dds_istream_init_well_formed (&is, os.m_index, os.m_buffer, os.m_xcdr_version);
  char strbuf[1024];
  dds_stream_print_key (&is, &desc, strbuf, sizeof (strbuf));
  tprintf ("print: %s\n", strbuf);

done:
  dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}


static bool eq_CdrStreamString_t1 (const void *va, const void *vb)
{
  const CdrStreamString_t1 *a = va;
  const CdrStreamString_t1 *b = vb;
  return strcmp (a->ws, b->ws) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamString_t1 (const void *va, const void *vb)
{
  const CdrStreamString_t1 *a = va;
  const CdrStreamString_t1 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamString_t2 (const void *va, const void *vb)
{
  const CdrStreamString_t2 *a = va;
  const CdrStreamString_t2 *b = vb;
  return strcmp (a->ws1, b->ws1) == 0 && strcmp (a->ws2, b->ws2) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamString_t2 (const void *va, const void *vb)
{
  const CdrStreamString_t2 *a = va;
  const CdrStreamString_t2 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamString_t3 (const void *va, const void *vb)
{
  const CdrStreamString_t3 *a = va;
  const CdrStreamString_t3 *b = vb;
  return strcmp (a->ws1a[0], b->ws1a[0]) == 0 && strcmp (a->ws1a[1], b->ws1a[1]) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamString_t3 (const void *va, const void *vb)
{
  const CdrStreamString_t3 *a = va;
  const CdrStreamString_t3 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamString_t4 (const void *va, const void *vb)
{
  const CdrStreamString_t4 *a = va;
  const CdrStreamString_t4 *b = vb;
  if (a->ws1s._length != b->ws1s._length)
    return false;
  for (uint32_t i = 0; i < a->ws1s._length; i++)
    if (strcmp (a->ws1s._buffer[i], b->ws1s._buffer[i]) != 0)
      return false;
  if (a->ws1bs._length != b->ws1bs._length)
    return false;
  for (uint32_t i = 0; i < a->ws1bs._length; i++)
    if (strcmp (a->ws1bs._buffer[i], b->ws1bs._buffer[i]) != 0)
      return false;
  if (a->k != b->k)
    return false;
  return true;
}

static bool eq_key_CdrStreamString_t4 (const void *va, const void *vb)
{
  const CdrStreamString_t4 *a = va;
  const CdrStreamString_t4 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamString_t5 (const void *va, const void *vb)
{
  const CdrStreamString_t5 *a = va;
  const CdrStreamString_t5 *b = vb;
  if (a->u._d != b->u._d)
    return false;
  switch (a->u._d)
  {
    case 1:
      if (strcmp (a->u._u.ws, b->u._u.ws) != 0)
        return false;
      break;
    case 2:
      if (strcmp (a->u._u.ws1, b->u._u.ws1) != 0)
        return false;
      break;
    case 3:
      if (a->u._u.wss._length != b->u._u.wss._length)
        return false;
      for (uint32_t i = 0; i < a->u._u.wss._length; i++)
        if (strcmp (a->u._u.wss._buffer[i], b->u._u.wss._buffer[i]) != 0)
          return false;
      break;
    case 4:
      if (a->u._u.ws1bs._length != b->u._u.ws1bs._length)
        return false;
      for (uint32_t i = 0; i < a->u._u.ws1bs._length; i++)
        if (strcmp (a->u._u.ws1bs._buffer[i], b->u._u.ws1bs._buffer[i]) != 0)
          return false;
      break;
    case 5:
      if (strcmp (a->u._u.ws1a[0], b->u._u.ws1a[0]) != 0)
        return false;
      if (strcmp (a->u._u.ws1a[1], b->u._u.ws1a[1]) != 0)
        return false;
      break;
    case 6:
      for (uint32_t j = 0; j < 2; j++)
      {
        if (a->u._u.ws1abs[j]._length != b->u._u.ws1abs[j]._length)
          return false;
        for (uint32_t i = 0; i < a->u._u.ws1abs[j]._length; i++)
          if (strcmp (a->u._u.ws1abs[j]._buffer[i], b->u._u.ws1abs[j]._buffer[i]) != 0)
            return false;
      }
      break;
    default:
      break;
  }
  if (a->k != b->k)
    return false;
  return true;
}

static bool eq_key_CdrStreamString_t5 (const void *va, const void *vb)
{
  const CdrStreamString_t5 *a = va;
  const CdrStreamString_t5 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamString_t6 (const void *va, const void *vb)
{
  const CdrStreamString_t6 *a = va;
  const CdrStreamString_t6 *b = vb;
  return strcmp (a->k, b->k) == 0;
}

static bool eq_key_CdrStreamString_t6 (const void *va, const void *vb)
{
  const CdrStreamString_t6 *a = va;
  const CdrStreamString_t6 *b = vb;
  return strcmp (a->k, b->k) == 0;
}

static bool eq_CdrStreamString_t7 (const void *va, const void *vb)
{
  const CdrStreamString_t7 *a = va;
  const CdrStreamString_t7 *b = vb;
  return strcmp (a->k[0], b->k[0]) == 0 && strcmp (a->k[1], b->k[1]) == 0;
}

static bool eq_key_CdrStreamString_t7 (const void *va, const void *vb)
{
  const CdrStreamString_t7 *a = va;
  const CdrStreamString_t7 *b = vb;
  return strcmp (a->k[0], b->k[0]) == 0 && strcmp (a->k[1], b->k[1]) == 0;
}

#define D(n, ...) (&CdrStreamString_ ## n ## _desc), eq_CdrStreamString_ ## n, eq_key_CdrStreamString_ ## n, (&(CdrStreamString_ ## n){ __VA_ARGS__ }), true, true, true, true, true
CU_Test (ddsc_cdrstream, check_string_valid)
{
  const struct test_cdr_params tests[] = {
    /* 0 */
    { D(t1, "",   2), XCDR2, CDR(STR0, PAD3, 32,2), CDR(32,2) },
    { D(t1, "a",  3), XCDR2, CDR(STR('a'), PAD2, 32,3), CDR(32,3) },
    { D(t1, "ab", 5), XCDR2, CDR(STR('a','b'), PAD1, 32,5), CDR(32,5) },
    { D(t2, "",   "",    2), XCDR2, CDR(STR0, PAD3, STR0, PAD3, 32,2), CDR(32,2) },
    { D(t2, "a",  "",    3), XCDR2, CDR(STR('a'), PAD2, STR0, PAD3, 32,3), CDR(32,3) },
    /* 5 */
    { D(t2, "",   "c",   5), XCDR2, CDR(STR0, PAD3, STR('c'), PAD2, 32,5), CDR(32,5) },
    { D(t2, "",   "cd",  7), XCDR2, CDR(STR0, PAD3, STR('c','d'), PAD1, 32,7), CDR(32,7) },
    { D(t2, "a",  "c",  11), XCDR2, CDR(STR('a'), PAD2, STR('c'), PAD2, 32,11), CDR(32,11) },
    { D(t2, "a",  "cd", 13), XCDR2, CDR(STR('a'), PAD2, STR('c','d'), PAD1, 32,13), CDR(32,13) },
    { D(t3, {"", ""},    2), XCDR2, CDR(DHDR(STR0, PAD3, STR0), PAD3, 32,2), CDR(32,2) },
    /* 10 */
    { D(t3, {"a", ""},   3), XCDR2, CDR(DHDR(STR('a'), PAD2, STR0), PAD3, 32,3), CDR(32,3) },
    { D(t3, {"", "c"},   5), XCDR2, CDR(DHDR(STR0, PAD3, STR('c')), PAD2, 32,5), CDR(32,5) },
    { D(t3, {"a", "c"},  7), XCDR2, CDR(DHDR(STR('a'), PAD2, STR('c')), PAD2, 32,7), CDR(32,7) },
    { D(t4, CSEQ0, CSEQ0, 2), XCDR2, CDR(DHDR(32,0), DHDR(32,0), 32,2), CDR(32,2) },
    { D(t4, STRS("a"), CSEQ0, 3), XCDR2, CDR(DHDR(32,1, STR('a')), PAD2, DHDR(32,0), 32,3), CDR(32,3) },
    /* 15 */
    { D(t4, STRS("a", "b"), CSEQ0, 5), XCDR2, CDR(DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2, DHDR(32,0), 32,5), CDR(32,5) },
    { D(t4, CSEQ0, STRSB("c"), 7), XCDR2, CDR(DHDR(32,0), DHDR(32,1, STR('c')), PAD2, 32,7), CDR(32,7) },
    { D(t4, CSEQ0, STRSB("c","d"), 11), XCDR2, CDR(DHDR(32,0), DHDR(32,2, STR('c'), PAD2, STR('d')), PAD2, 32,11), CDR(32,11) },
    { D(t4, STRS("a"), STRSB("c"), 13), XCDR2, CDR(DHDR(32,1, STR('a')), PAD2, DHDR(32,1, STR('c')), PAD2, 32,13), CDR(32,13) },
    { D(t4, STRS("a"), STRSB("c","d"), 17), XCDR2, CDR(DHDR(32,1, STR('a')), PAD2, DHDR(32,2, STR('c'), PAD2, STR('d')), PAD2, 32,17), CDR(32,17) },
    /* 20 */
    { D(t4, STRS("a", "b"), STRSB("c"), 19), XCDR2, CDR(DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2, DHDR(32,1, STR('c')), PAD2, 32,19), CDR(32,19) },
    { D(t4, STRS("a", "b"), STRSB("c","d"), 23), XCDR2, CDR(DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2, DHDR(32,2, STR('c'), PAD2, STR('d')), PAD2, 32,23), CDR(32,23) },
    { D(t5, {0}, 2), XCDR2, CDR(32,0, 32,2), CDR(32,2) },
    { D(t5, {1,{.ws="abcd"}}, 3), XCDR2, CDR(32,1, STR('a','b','c','d'), PAD3, 32,3), CDR(32,3) },
    { D(t5, {2,{.ws1="a"}}, 5), XCDR2, CDR(32,2, STR('a'), PAD2, 32,5), CDR(32,5) },
    /* 25 */
    { D(t5, {3,{.wss=CSEQ0}}, 7), XCDR2, CDR(32,3, DHDR(32,0), 32,7), CDR(32,7) },
    { D(t5, {3,{.wss=STRS("a","b")}}, 11), XCDR2, CDR(32,3, DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2, 32,11), CDR(32,11) },
    { D(t5, {4,{.ws1bs=STRSB("a","b")}}, 13), XCDR2, CDR(32,4, DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2, 32,13), CDR(32,13) },
    { D(t5, {5,{.ws1a={"a","b"}}}, 17), XCDR2, CDR(32,5, DHDR(STR('a'), PAD2, STR('b')), PAD2, 32,17), CDR(32,17) },
    { D(t5, {6,{.ws1abs={STRSB("a","b"),STRSB("c","d")}}}, 19), XCDR2,
      CDR(32,6,
        DHDR(DHDR(32,2, STR('a'), PAD2, STR('b')), PAD2,
             DHDR(32,2, STR('c'), PAD2, STR('d'))),
          PAD2, 32,19),
      CDR(32,19) },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
    test_cdr_key (&tests[i]);
  }
}
#undef D


#define D(n, keyvalid_, ...) (&CdrStreamString_ ## n ## _desc), eq_CdrStreamString_ ## n, eq_key_CdrStreamString_ ## n, (&(CdrStreamString_ ## n){ __VA_ARGS__ }), false, keyvalid_, true, false, keyvalid_, XCDR2
CU_Test (ddsc_cdrstream, check_string_invalid)
{
  const struct test_cdr_params tests[] = {
    { D(t2, true, {'a','b'}, "cd", 3), 0,NULL, CDR(32,3) },
    { D(t3, true, { "a", {'c','d'} }, 5), 0,NULL, CDR(32,5) },
    { D(t4, true, CSEQ0, STRSB({'c','d'}), 7), 0,NULL, CDR(32,7) },
    { D(t5, true, { 2, { .ws1 = {'a','b'} } }, 11), 0,NULL, CDR(32,11) },
    { D(t5, true, { 4, { .ws1bs = STRSB({'c','d'}) } }, 13), 0,NULL, CDR(32,13) },
    { D(t5, true, { 5, { .ws1a = { "a", {'c','d'} } } }, 17), 0,NULL, CDR(32,17) },
    { D(t5, true, { 6, { .ws1abs = { CSEQ0, STRSB({'c','d'}) } } }, 19), 0,NULL, CDR(32,19) },
    { D(t6, false, {'a','b'}), 0,NULL, 0,NULL },
    { D(t7, false, { "a", {'a','b'} }), 0,NULL, 0,NULL },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
    test_cdr_key (&tests[i]);
  }
}
#undef D


static bool eq_CdrStreamWstring_t1 (const void *va, const void *vb)
{
  const CdrStreamWstring_t1 *a = va;
  const CdrStreamWstring_t1 *b = vb;
  return wcscmp (a->ws, b->ws) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamWstring_t1 (const void *va, const void *vb)
{
  const CdrStreamWstring_t1 *a = va;
  const CdrStreamWstring_t1 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamWstring_t2 (const void *va, const void *vb)
{
  const CdrStreamWstring_t2 *a = va;
  const CdrStreamWstring_t2 *b = vb;
  return wcscmp (a->ws1, b->ws1) == 0 && wcscmp (a->ws2, b->ws2) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamWstring_t2 (const void *va, const void *vb)
{
  const CdrStreamWstring_t2 *a = va;
  const CdrStreamWstring_t2 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamWstring_t3 (const void *va, const void *vb)
{
  const CdrStreamWstring_t3 *a = va;
  const CdrStreamWstring_t3 *b = vb;
  return wcscmp (a->ws1a[0], b->ws1a[0]) == 0 && wcscmp (a->ws1a[1], b->ws1a[1]) == 0 && a->k == b->k;
}

static bool eq_key_CdrStreamWstring_t3 (const void *va, const void *vb)
{
  const CdrStreamWstring_t3 *a = va;
  const CdrStreamWstring_t3 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamWstring_t4 (const void *va, const void *vb)
{
  const CdrStreamWstring_t4 *a = va;
  const CdrStreamWstring_t4 *b = vb;
  if (a->ws1s._length != b->ws1s._length)
    return false;
  for (uint32_t i = 0; i < a->ws1s._length; i++)
    if (wcscmp (a->ws1s._buffer[i], b->ws1s._buffer[i]) != 0)
      return false;
  if (a->ws1bs._length != b->ws1bs._length)
    return false;
  for (uint32_t i = 0; i < a->ws1bs._length; i++)
    if (wcscmp (a->ws1bs._buffer[i], b->ws1bs._buffer[i]) != 0)
      return false;
  if (a->k != b->k)
    return false;
  return true;
}

static bool eq_key_CdrStreamWstring_t4 (const void *va, const void *vb)
{
  const CdrStreamWstring_t4 *a = va;
  const CdrStreamWstring_t4 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamWstring_t5 (const void *va, const void *vb)
{
  const CdrStreamWstring_t5 *a = va;
  const CdrStreamWstring_t5 *b = vb;
  if (a->u._d != b->u._d)
    return false;
  switch (a->u._d)
  {
    case 1:
      if (wcscmp (a->u._u.ws, b->u._u.ws) != 0)
        return false;
      break;
    case 2:
      if (wcscmp (a->u._u.ws1, b->u._u.ws1) != 0)
        return false;
      break;
    case 3:
      if (a->u._u.wss._length != b->u._u.wss._length)
        return false;
      for (uint32_t i = 0; i < a->u._u.wss._length; i++)
        if (wcscmp (a->u._u.wss._buffer[i], b->u._u.wss._buffer[i]) != 0)
          return false;
      break;
    case 4:
      if (a->u._u.ws1bs._length != b->u._u.ws1bs._length)
        return false;
      for (uint32_t i = 0; i < a->u._u.ws1bs._length; i++)
        if (wcscmp (a->u._u.ws1bs._buffer[i], b->u._u.ws1bs._buffer[i]) != 0)
          return false;
      break;
    case 5:
      if (wcscmp (a->u._u.ws1a[0], b->u._u.ws1a[0]) != 0)
        return false;
      if (wcscmp (a->u._u.ws1a[1], b->u._u.ws1a[1]) != 0)
        return false;
      break;
    case 6:
      for (uint32_t j = 0; j < 2; j++)
      {
        if (a->u._u.ws1abs[j]._length != b->u._u.ws1abs[j]._length)
          return false;
        for (uint32_t i = 0; i < a->u._u.ws1abs[j]._length; i++)
          if (wcscmp (a->u._u.ws1abs[j]._buffer[i], b->u._u.ws1abs[j]._buffer[i]) != 0)
            return false;
      }
      break;
    default:
      break;
  }
  if (a->k != b->k)
    return false;
  return true;
}

static bool eq_key_CdrStreamWstring_t5 (const void *va, const void *vb)
{
  const CdrStreamWstring_t5 *a = va;
  const CdrStreamWstring_t5 *b = vb;
  return a->k == b->k;
}

static bool eq_CdrStreamWstring_t6 (const void *va, const void *vb)
{
  const CdrStreamWstring_t6 *a = va;
  const CdrStreamWstring_t6 *b = vb;
  return wcscmp (a->k, b->k) == 0;
}

static bool eq_key_CdrStreamWstring_t6 (const void *va, const void *vb)
{
  const CdrStreamWstring_t6 *a = va;
  const CdrStreamWstring_t6 *b = vb;
  return wcscmp (a->k, b->k) == 0;
}

static bool eq_CdrStreamWstring_t7 (const void *va, const void *vb)
{
  const CdrStreamWstring_t7 *a = va;
  const CdrStreamWstring_t7 *b = vb;
  return wcscmp (a->k[0], b->k[0]) == 0 && wcscmp (a->k[1], b->k[1]) == 0;
}

static bool eq_key_CdrStreamWstring_t7 (const void *va, const void *vb)
{
  const CdrStreamWstring_t7 *a = va;
  const CdrStreamWstring_t7 *b = vb;
  return wcscmp (a->k[0], b->k[0]) == 0 && wcscmp (a->k[1], b->k[1]) == 0;
}

#define D(n, ...) (&CdrStreamWstring_ ## n ## _desc), eq_CdrStreamWstring_ ## n, eq_key_CdrStreamWstring_ ## n, (&(CdrStreamWstring_ ## n){ __VA_ARGS__ }), true, true, true, true, true
CU_Test (ddsc_cdrstream, check_wstring_valid)
{
  const struct test_cdr_params tests[] = {
    /* 0 */
    { D(t1, L"",   2), XCDR2, CDR(WSTR0, 32,2), CDR(32,2) },
    { D(t1, L"a",  3), XCDR2, CDR(WSTR('a'), PAD2, 32,3), CDR(32,3) },
    { D(t1, L"ab", 5), XCDR2, CDR(WSTR('a','b'), 32,5), CDR(32,5) },
    { D(t2, L"",   L"",    2), XCDR2, CDR(WSTR0, WSTR0, 32,2), CDR(32,2) },
    { D(t2, L"a",  L"",    3), XCDR2, CDR(WSTR('a'), PAD2, WSTR0, 32,3), CDR(32,3) },
    /* 5 */
    { D(t2, L"",   L"c",   5), XCDR2, CDR(WSTR0, WSTR('c'), PAD2, 32,5), CDR(32,5) },
    { D(t2, L"",   L"cd",  7), XCDR2, CDR(WSTR0, WSTR('c','d'), 32,7), CDR(32,7) },
    { D(t2, L"a",  L"c",  11), XCDR2, CDR(WSTR('a'), PAD2, WSTR('c'), PAD2, 32,11), CDR(32,11) },
    { D(t2, L"a",  L"cd", 13), XCDR2, CDR(WSTR('a'), PAD2, WSTR('c','d'), 32,13), CDR(32,13) },
    { D(t3, {L"", L""},    2), XCDR2, CDR(DHDR(WSTR0, WSTR0), 32,2), CDR(32,2) },
    /* 10 */
    { D(t3, {L"a", L""},   3), XCDR2, CDR(DHDR(WSTR('a'), PAD2, WSTR0), 32,3), CDR(32,3) },
    { D(t3, {L"", L"c"},   5), XCDR2, CDR(DHDR(WSTR0, WSTR('c')), PAD2, 32,5), CDR(32,5) },
    { D(t3, {L"a", L"c"},  7), XCDR2, CDR(DHDR(WSTR('a'), PAD2, WSTR('c')), PAD2, 32,7), CDR(32,7) },
    { D(t4, CSEQ0, CSEQ0, 2), XCDR2, CDR(DHDR(32,0), DHDR(32,0), 32,2), CDR(32,2) },
    { D(t4, WSTRS(L"a"), CSEQ0, 3), XCDR2, CDR(DHDR(32,1, WSTR('a')), PAD2, DHDR(32,0), 32,3), CDR(32,3) },
    /* 15 */
    { D(t4, WSTRS(L"a", L"b"), CSEQ0, 5), XCDR2, CDR(DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2, DHDR(32,0), 32,5), CDR(32,5) },
    { D(t4, CSEQ0, WSTRSB(L"c"), 7), XCDR2, CDR(DHDR(32,0), DHDR(32,1, WSTR('c')), PAD2, 32,7), CDR(32,7) },
    { D(t4, CSEQ0, WSTRSB(L"c",L"d"), 11), XCDR2, CDR(DHDR(32,0), DHDR(32,2, WSTR('c'), PAD2, WSTR('d')), PAD2, 32,11), CDR(32,11) },
    { D(t4, WSTRS(L"a"), WSTRSB(L"c"), 13), XCDR2, CDR(DHDR(32,1, WSTR('a')), PAD2, DHDR(32,1, WSTR('c')), PAD2, 32,13), CDR(32,13) },
    { D(t4, WSTRS(L"a"), WSTRSB(L"c",L"d"), 17), XCDR2, CDR(DHDR(32,1, WSTR('a')), PAD2, DHDR(32,2, WSTR('c'), PAD2, WSTR('d')), PAD2, 32,17), CDR(32,17) },
    /* 20 */
    { D(t4, WSTRS(L"a", L"b"), WSTRSB(L"c"), 19), XCDR2, CDR(DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2, DHDR(32,1, WSTR('c')), PAD2, 32,19), CDR(32,19) },
    { D(t4, WSTRS(L"a", L"b"), WSTRSB(L"c",L"d"), 23), XCDR2, CDR(DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2, DHDR(32,2, WSTR('c'), PAD2, WSTR('d')), PAD2, 32,23), CDR(32,23) },
    { D(t5, {0}, 2), XCDR2, CDR(32,0, 32,2), CDR(32,2) },
    { D(t5, {1,{.ws=L"abcd"}}, 3), XCDR2, CDR(32,1, WSTR('a','b','c','d'), 32,3), CDR(32,3) },
    { D(t5, {2,{.ws1=L"a"}}, 5), XCDR2, CDR(32,2, WSTR('a'), PAD2, 32,5), CDR(32,5) },
    /* 25 */
    { D(t5, {3,{.wss=CSEQ0}}, 7), XCDR2, CDR(32,3, DHDR(32,0), 32,7), CDR(32,7) },
    { D(t5, {3,{.wss=WSTRS(L"a",L"b")}}, 11), XCDR2, CDR(32,3, DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2, 32,11), CDR(32,11) },
    { D(t5, {4,{.ws1bs=WSTRSB(L"a",L"b")}}, 13), XCDR2, CDR(32,4, DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2, 32,13), CDR(32,13) },
    { D(t5, {5,{.ws1a={L"a",L"b"}}}, 17), XCDR2, CDR(32,5, DHDR(WSTR('a'), PAD2, WSTR('b')), PAD2, 32,17), CDR(32,17) },
    { D(t5, {6,{.ws1abs={WSTRSB(L"a",L"b"),WSTRSB(L"c",L"d")}}}, 19), XCDR2,
      CDR(32,6,
        DHDR(DHDR(32,2, WSTR('a'), PAD2, WSTR('b')), PAD2,
             DHDR(32,2, WSTR('c'), PAD2, WSTR('d'))),
          PAD2, 32,19),
      CDR(32,19) },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
    test_cdr_key (&tests[i]);
  }
}
#undef D


#define D(n, keyvalid_, ...) (&CdrStreamWstring_ ## n ## _desc), eq_CdrStreamWstring_ ## n, eq_key_CdrStreamWstring_ ## n, (&(CdrStreamWstring_ ## n){ __VA_ARGS__ }), false, keyvalid_, true, false, keyvalid_, XCDR2
CU_Test (ddsc_cdrstream, check_wstring_invalid)
{
  const struct test_cdr_params tests[] = {
    { D(t2, true, {L'a',L'b'}, L"cd", 3), 0,NULL, CDR(32,3) },
    { D(t3, true, { L"a", {L'c',L'd'} }, 5), 0,NULL, CDR(32,5) },
    { D(t4, true, CSEQ0, WSTRSB({L'c',L'd'}), 7), 0,NULL, CDR(32,7) },
    { D(t5, true, { 2, { .ws1 = {L'a',L'b'} } }, 11), 0,NULL, CDR(32,11) },
    { D(t5, true, { 4, { .ws1bs = WSTRSB({L'c',L'd'}) } }, 13), 0,NULL, CDR(32,13) },
    { D(t5, true, { 5, { .ws1a = { L"a", {L'c',L'd'} } } }, 17), 0,NULL, CDR(32,17) },
    { D(t5, true, { 6, { .ws1abs = { CSEQ0, WSTRSB({L'c',L'd'}) } } }, 19), 0,NULL, CDR(32,19) },
    { D(t6, false, {L'a',L'b'}), 0,NULL, 0,NULL },
    { D(t7, false, { L"a", {L'a',L'b'} }), 0,NULL, 0,NULL },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
    test_cdr_key (&tests[i]);
  }
}
#undef D


CU_Test (ddsc_cdrstream, sequence_string_wstring_free_contents_release_false)
{
  char wr1_s0[] = "abc";
  char wr2_s0[] = "";
  wchar_t wr1_w0[] = L"abc";
  wchar_t wr2_w0[] = L"";
  char *wr1_ss[] = { wr1_s0 };
  char *wr2_ss[] = { wr2_s0 };
  wchar_t *wr1_ws[] = { wr1_w0 };
  wchar_t *wr2_ws[] = { wr2_w0 };
  CdrStreamStringWstring_t1 wr1 = {
    .ss = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = wr1_ss },
    .ws = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = wr1_ws },
    .k = 1
  };
  CdrStreamStringWstring_t1 wr2 = {
    .ss = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = wr2_ss },
    .ws = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = wr2_ws },
    .k = 2
  };

  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamStringWstring_t1_desc);
  assert (desc.ops.ops);

  dds_ostream_t os1;
  dds_ostream_t os2;
  dds_ostream_init (&os1, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  dds_ostream_init (&os2, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
  bool ret = dds_stream_write_sample (&os1, &dds_cdrstream_default_allocator, &wr1, &desc);
  CU_ASSERT_FATAL (ret);
  ret = dds_stream_write_sample (&os2, &dds_cdrstream_default_allocator, &wr2, &desc);
  CU_ASSERT_FATAL (ret);

  char *rd_ss[1] = { NULL };
  wchar_t *rd_ws[1] = { NULL };
  CdrStreamStringWstring_t1 sample_rd = {
    .ss = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = rd_ss },
    .ws = { ._length = 1, ._maximum = 1, ._release = false, ._buffer = rd_ws },
    .k = 0
  };

  dds_istream_t is;
  dds_istream_init_well_formed (&is, os1.m_index, os1.m_buffer, os1.m_xcdr_version);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  CU_ASSERT_FATAL (strcmp (sample_rd.ss._buffer[0], "abc") == 0);
  CU_ASSERT_FATAL (wcscmp (sample_rd.ws._buffer[0], L"abc") == 0);
  CU_ASSERT_EQ_FATAL (sample_rd.k, 1);

  dds_sample_free (&sample_rd, &CdrStreamStringWstring_t1_desc, DDS_FREE_CONTENTS);
  CU_ASSERT_FATAL (sample_rd.ss._buffer == rd_ss);
  CU_ASSERT_FATAL (sample_rd.ws._buffer == rd_ws);
  CU_ASSERT_FATAL (sample_rd.ss._buffer[0] != NULL);
  CU_ASSERT_FATAL (sample_rd.ws._buffer[0] != NULL);

  dds_istream_init_well_formed (&is, os2.m_index, os2.m_buffer, os2.m_xcdr_version);
  dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
  CU_ASSERT_EQ_FATAL (is.m_index, is.m_size);
  CU_ASSERT_FATAL (strcmp (sample_rd.ss._buffer[0], "") == 0);
  CU_ASSERT_FATAL (wcscmp (sample_rd.ws._buffer[0], L"") == 0);
  CU_ASSERT_EQ_FATAL (sample_rd.k, 2);

  ddsrt_free (sample_rd.ss._buffer[0]);
  ddsrt_free (sample_rd.ws._buffer[0]);
  dds_ostream_fini (&os2, &dds_cdrstream_default_allocator);
  dds_ostream_fini (&os1, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}


static bool eq_CdrStreamMutable_t1 (const void *va, const void *vb)
{
  const CdrStreamMutable_t1 *a = va;
  const CdrStreamMutable_t1 *b = vb;
  return (a->f1 == b->f1 && a->f2._length == b->f2._length &&
          (a->f2._length == 0 || memcmp (a->f2._buffer, b->f2._buffer, a->f2._length) == 0));
}

#define D(n, ...) (&CdrStreamMutable_ ## n ## _desc), eq_CdrStreamMutable_ ## n, NULL, (&(CdrStreamMutable_ ## n){ __VA_ARGS__ }), true, true, true
#define D_NOWRITE(n, ...) (&CdrStreamMutable_ ## n ## _desc), eq_CdrStreamMutable_ ## n, NULL, (&(CdrStreamMutable_ ## n){ __VA_ARGS__ }), true, true, false
CU_Test (ddsc_cdrstream, check_mutable_paramlen)
{
  const struct test_cdr_params tests[] = {
    //{ D(t1, 0x12345678, {0}), XCDR1, CDR(32,0, 32,2), 0,NULL },
    { D(t1, 0x12345678, {0}),         true,  true, XCDR2, CDR(DHDR(32,0x20000001,      32,0x12345678, 32,0x60000002,32,0)), 0,NULL },
    { D_NOWRITE(t1, 0x12345678, {0}), true,  true, XCDR2, CDR(DHDR(32,0x40000001,32,4, 32,0x12345678, 32,0x60000002,32,0)), 0,NULL },
    { D_NOWRITE(t1, 0x12345678, {0}), false, false, XCDR2,
      CDR(DHDR(/*f1*/32,0x40000001,32,12, 32,0x12345678, /*fake header*/32,0x60000002,32,100000000, /*f2*/32,0x60000002,32,0)),
      0,NULL },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
  }
}
#undef D


#define OPT(type_, val_) (type_[]){val_}
#define OPTi32(val_) OPT(int32_t,val_)
#define OPTi64(val_) OPT(int64_t,val_)
#define OPTNULL NULL

#define D(n, ...) (&CdrStreamXcdr1Optional_ ## n ## _desc), eq_CdrStreamXcdr1Optional_ ## n, NULL, (&(CdrStreamXcdr1Optional_ ## n){ __VA_ARGS__ }), true, true, true, true, true

static bool eq_CdrStreamXcdr1Optional_t1 (const void *va, const void *vb)
{
  const CdrStreamXcdr1Optional_t1 *a = va;
  const CdrStreamXcdr1Optional_t1 *b = vb;
  if (a->k != b->k)
    return false;
  if ((a->f1 == NULL) != (b->f1 == NULL))
    return false;
  if (a->f1 && *a->f1 != *b->f1)
    return false;
  return true;
}

static bool eq_CdrStreamXcdr1Optional_t2 (const void *va, const void *vb)
{
  const CdrStreamXcdr1Optional_t2 *a = va;
  const CdrStreamXcdr1Optional_t2 *b = vb;
  if (a->k != b->k || a->f0 != b->f0 || a->f2 != b->f2)
    return false;
  if ((a->f1 == NULL) != (b->f1 == NULL))
    return false;
  if (a->f1 && *a->f1 != *b->f1)
    return false;
  return true;
}

static bool eq_CdrStreamXcdr1Optional_t3 (const void *va, const void *vb)
{
  const CdrStreamXcdr1Optional_t3 *a = va;
  const CdrStreamXcdr1Optional_t3 *b = vb;
  if (a->k != b->k || a->f2 != b->f2)
    return false;
  if ((a->f1 == NULL) != (b->f1 == NULL))
    return false;
  if (a->f1 && *a->f1 != *b->f1)
    return false;
  return true;
}

CU_Test (ddsc_cdrstream, check_xcdr1_optional_valid)
{
  const struct test_cdr_params tests[] = {
    { D(t1, OPTi32(1), 2),  XCDR1, CDR(PHDR_EXT(0,4), 32,1, 32,2) },
    { D(t1, OPTNULL, 2),    XCDR1, CDR(PHDR_EXT(0,0), 32,2) },

    { D(t2, 1, OPTi32(1), 3ULL, 2), XCDR1, CDR(32,1, PHDR_EXT(1,4), 32,1, PAD4, 64,3, 32,2) },
    { D(t2, 1, OPTNULL, 3ULL, 2),   XCDR1, CDR(32,1, PHDR_EXT(1,0), 64,3, 32,2) },

    { D(t3, OPTi64(1), 3ULL, 2),    XCDR1, CDR(PHDR_EXT(0,8), 64,1, PAD4, 64,3, 32,2) },
    { D(t3, OPTNULL, 3ULL, 2),      XCDR1, CDR(PHDR_EXT(0,0), PAD4, 64,3, 32,2) },
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" for desc %s\n", i, tests[i].desc->m_typename);
    test_cdr (&tests[i]);
  }
}
#undef D

CU_Test (ddsc_cdrstream, check_xcdr1_optional_trusted_read_without_mid_table)
{
  const struct {
    bool present;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { true,  CDR(PHDR(0, 4), 32, 11, 32, 2) },
    { false, CDR(PHDR(0, 0), 32, 2) }
  };

  struct dds_cdrstream_desc desc_norm, desc_read;
  dds_cdrstream_desc_from_topic_desc (&desc_norm, &CdrStreamXcdr1Optional_t1_desc);
  dds_cdrstream_desc_init (&desc_read, &dds_cdrstream_default_allocator,
      CdrStreamXcdr1Optional_t1_desc.m_size, CdrStreamXcdr1Optional_t1_desc.m_align,
      CdrStreamXcdr1Optional_t1_desc.m_flagset, CdrStreamXcdr1Optional_t1_desc.m_ops,
      NULL, 0);

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    uint32_t actual_size = 0;

    void *legacy_cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    enum dds_stream_normalize_result norm_res = dds_stream_normalize (legacy_cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc_read, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_ERROR);
    ddsrt_free (legacy_cdr);

    norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc_norm, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ_FATAL (actual_size, tests[i].cdrsize);

    CdrStreamXcdr1Optional_t1 sample = { 0 };
    dds_istream_t is;
    dds_istream_init_well_formed (&is, actual_size, cdr, DDSI_RTPS_CDR_ENC_VERSION_1);
    dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc_read);
    CU_ASSERT_EQ_FATAL (sample.f1 != NULL, tests[i].present);
    if (sample.f1)
      CU_ASSERT_EQ_FATAL (*sample.f1, 11);
    CU_ASSERT_EQ_FATAL (sample.k, 2);
    CU_ASSERT_EQ_FATAL (is.m_index, actual_size);

    dds_stream_free_sample (&sample, &dds_cdrstream_default_allocator, desc_read.ops.ops);
    ddsrt_free (cdr);
  }

  dds_cdrstream_desc_fini (&desc_read, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc_norm, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_xcdr1_mutable_zero_length_member_normalize)
{
  const struct {
    const char *name;
    enum dds_stream_normalize_result result;
    uint32_t f1;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "unknown-zero-length", DDS_STREAM_NORMALIZE_SUCCESS, 0, CDR(PHDR(3, 0), PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "unknown-zero-length-mu", DDS_STREAM_NORMALIZE_ERROR, 0, CDR(PHDR(DDS_XCDR1_PL_SHORT_FLAG_MU | 3, 0), PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "known-uint32-zero-length", DDS_STREAM_NORMALIZE_ERROR, 0, CDR(PHDR(1, 0), PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "known-sequence-zero-length", DDS_STREAM_NORMALIZE_ERROR, 0, CDR(PHDR(2, 0), PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "known-uint32-present", DDS_STREAM_NORMALIZE_SUCCESS, 7, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) }
  };
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamMutable_t1_desc);

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf ("running test %s\n", tests[i].name);
    uint32_t actual_size = 0;
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    const enum dds_stream_normalize_result norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, tests[i].result);
    if (norm_res == DDS_STREAM_NORMALIZE_SUCCESS)
    {
      CdrStreamMutable_t1 sample = { 0 };
      dds_istream_t is;
      dds_istream_init_well_formed (&is, actual_size, cdr, DDSI_RTPS_CDR_ENC_VERSION_1);
      dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT_EQ_FATAL (sample.f1, tests[i].f1);
      CU_ASSERT_EQ_FATAL (sample.f2._length, 0);
      CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
      dds_stream_free_sample (&sample, &dds_cdrstream_default_allocator, desc.ops.ops);
    }
    ddsrt_free (cdr);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_xcdr1_mutable_union_reserved_pid_normalize)
{
  // The reader takes the parameter that follows the discriminator as the selected
  // union member whatever its parameter id, so a reserved id must not be accepted
  // and skipped unchecked: the 4 bytes below are a string length, not a string.
  const struct {
    const char *name;
    enum dds_stream_normalize_result result;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "member", DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(0, 4), 32,1, PHDR(1, 8), STR('a','b','c'), PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "reserved-pid", DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(0, 4), 32,1, PHDR(0x3f04, 4), 32,0x10000000, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) }
  };
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamMutable_reserved_choice_desc);

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf ("running test %s\n", tests[i].name);
    uint32_t actual_size = 0;
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    const enum dds_stream_normalize_result norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_1, &desc, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, tests[i].result);
    if (norm_res == DDS_STREAM_NORMALIZE_SUCCESS)
    {
      CdrStreamMutable_reserved_choice sample = { 0 };
      dds_istream_t is;
      dds_istream_init_well_formed (&is, actual_size, cdr, DDSI_RTPS_CDR_ENC_VERSION_1);
      dds_stream_read_sample (&is, &sample, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT_EQ_FATAL (sample._d, 1);
      CU_ASSERT_STREQ_FATAL (sample._u.text, "abc");
      dds_stream_free_sample (&sample, &dds_cdrstream_default_allocator, desc.ops.ops);
    }
    ddsrt_free (cdr);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, check_mutable_required_members_normalize)
{
  const struct {
    const char *name;
    const dds_topic_descriptor_t *topic_desc;
    enum dds_cdr_enc_version xcdr_version;
    enum dds_stream_normalize_result result;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "key-xcdr1-empty", &CdrStreamMutable_key_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "key-xcdr1-f1-only", &CdrStreamMutable_key_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "key-xcdr1-f2-present", &CdrStreamMutable_key_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(2, 4), 32, 9, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "mu-xcdr1-empty", &CdrStreamMutable_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "mu-xcdr1-f1-only", &CdrStreamMutable_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "mu-xcdr1-f2-present", &CdrStreamMutable_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(2, 4), 32, 9, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "optional-mu-xcdr1-empty", &CdrStreamMutable_optional_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "optional-mu-xcdr1-f1-only", &CdrStreamMutable_optional_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },

    { "key-xcdr2-empty", &CdrStreamMutable_key_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_ERROR, CDR(32, 0) },
    { "key-xcdr2-f1-only", &CdrStreamMutable_key_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_ERROR, CDR(DHDR(32, 0x20000001, 32, 7)) },
    { "key-xcdr2-f2-present", &CdrStreamMutable_key_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, CDR(DHDR(32, 0x20000002, 32, 9)) },
    { "mu-xcdr2-empty", &CdrStreamMutable_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_ERROR, CDR(32, 0) },
    { "mu-xcdr2-f1-only", &CdrStreamMutable_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_ERROR, CDR(DHDR(32, 0x20000001, 32, 7)) },
    { "mu-xcdr2-f2-present", &CdrStreamMutable_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, CDR(DHDR(32, 0x20000002, 32, 9)) },
    { "optional-mu-xcdr2-empty", &CdrStreamMutable_optional_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, CDR(32, 0) },
    { "optional-mu-xcdr2-f1-only", &CdrStreamMutable_optional_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, CDR(DHDR(32, 0x20000001, 32, 7)) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf ("running test %s\n", tests[i].name);
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, tests[i].topic_desc), DDS_RETCODE_OK);
    uint32_t actual_size = 0;
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    const enum dds_stream_normalize_result norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, tests[i].xcdr_version, &desc, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, tests[i].result);
    if (norm_res == DDS_STREAM_NORMALIZE_SUCCESS)
      CU_ASSERT_EQ_FATAL (actual_size, tests[i].cdrsize);
    ddsrt_free (cdr);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}

static void check_mutable_selected_arm (const struct dds_cdrstream_desc *reader, enum dds_cdr_enc_version version)
{
  /* A complete two_fields, then the same value without its base or derived member. */
  const struct field_list {
    uint32_t size;
    const uint8_t *cdr;
  } xcdr1[] = {
    { CDR(PHDR(1, 4), 32, 34, PHDR(2, 4), 32, 56, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { CDR(PHDR(2, 4), 32, 56, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { CDR(PHDR(1, 4), 32, 34, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) }
  }, xcdr2[] = {
    { CDR(DHDR(32, 0x20000001, 32, 34, 32, 0x20000002, 32, 56)) },
    { CDR(DHDR(32, 0x20000002, 32, 56)) },
    { CDR(DHDR(32, 0x20000001, 32, 34)) }
  };
  const struct field_list *fields = version == XCDR1 ? xcdr1 : xcdr2;
  for (size_t i = 0; i < sizeof (xcdr1) / sizeof (xcdr1[0]); i++)
  {
    /* The full sample begins with a complete ordinary member. Both encodings
       align the mutable arm to four bytes after the union's char discriminator. */
    const uint32_t key_size = 4 + fields[i].size;
    const uint32_t size = fields[0].size + key_size;
    uint8_t *data = ddsrt_calloc (1, size);
    uint8_t *key = data + fields[0].size;
    memcpy (data, fields[0].cdr, fields[0].size);
    key[0] = 'a';
    memcpy (key + 4, fields[i].cdr, fields[i].size);

    const enum dds_stream_normalize_result expected = i == 0 ? DDS_STREAM_NORMALIZE_SUCCESS : DDS_STREAM_NORMALIZE_ERROR;
    uint32_t actual_size;
    CU_ASSERT_EQ (dds_stream_normalize (data, size, false, version, reader, false, &actual_size), expected);
    if (expected == DDS_STREAM_NORMALIZE_SUCCESS)
      CU_ASSERT_EQ (actual_size, size);
    CU_ASSERT_EQ (dds_stream_normalize (key, key_size, false, version, reader, true, &actual_size), expected);
    if (expected == DDS_STREAM_NORMALIZE_SUCCESS)
      CU_ASSERT_EQ (actual_size, key_size);
    ddsrt_free (data);
  }
}

static void check_mutable_shared_union_key (const dds_topic_descriptor_t *topic_desc, bool declared_key)
{
  const CdrStreamMutable_older sample = {
    .ordinary.first = 12,
    .choice = { ._d = 'a', ._u.implicit_fields = { .parent.first = 34, .added = 56 } }
  };
  const struct dds_cdrstream_allocator *alloc = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc writer, reader;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&writer, &CdrStreamMutable_older_desc), DDS_RETCODE_OK);
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&reader, topic_desc), DDS_RETCODE_OK);
  for (enum dds_cdr_enc_version version = XCDR1; version <= XCDR2; version++)
  {
    dds_ostream_t os;
    dds_ostream_init (&os, alloc, 0, version);
    CU_ASSERT_FATAL (dds_stream_write_sample (&os, alloc, &sample, &writer));
    uint32_t actual_size;
    const enum dds_stream_normalize_result expected = declared_key ? DDS_STREAM_NORMALIZE_ERROR : DDS_STREAM_NORMALIZE_SUCCESS;
    CU_ASSERT_EQ_FATAL (dds_stream_normalize (os.m_buffer, os.m_index, false, version, &reader, false, &actual_size), expected);
    if (!declared_key)
    {
      CdrStreamMutable_newer result = { 0 };
      dds_istream_t is;
      dds_istream_init_well_formed (&is, actual_size, os.m_buffer, version);
      dds_stream_read_sample (&is, &result, alloc, &reader);
      CU_ASSERT_EQ (result.ordinary.parent.first, sample.ordinary.first);
      CU_ASSERT_EQ (result.ordinary.added, 0);
      CU_ASSERT_EQ (result.choice._d, sample.choice._d);
      CU_ASSERT_EQ (result.choice._u.implicit_fields.parent.first, sample.choice._u.implicit_fields.parent.first);
      CU_ASSERT_EQ (result.choice._u.implicit_fields.added, sample.choice._u.implicit_fields.added);
      check_mutable_selected_arm (&reader, version);
    }
    CU_ASSERT_EQ (dds_stream_normalize_with_flags (os.m_buffer, os.m_index, false, version, &reader, false,
      DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING, &actual_size), DDS_STREAM_NORMALIZE_ERROR);
    dds_ostream_fini (&os, alloc);
  }
  dds_cdrstream_desc_fini (&reader, alloc);
  dds_cdrstream_desc_fini (&writer, alloc);
}

CU_Test (ddsc_cdrstream, mutable_shared_union_key)
{
  check_mutable_shared_union_key (&CdrStreamMutable_newer_desc, false);
  check_mutable_shared_union_key (&CdrStreamMutable_declared_desc, true);
#ifdef DDS_HAS_TYPELIB
  const dds_entity_t participant = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);
  const dds_entity_t topic = dds_create_topic (participant, &CdrStreamMutable_newer_desc, "MutableSharedUnionKey", NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_typeinfo_t *type_info;
  CU_ASSERT_EQ_FATAL (dds_get_typeinfo (topic, &type_info), DDS_RETCODE_OK);
  dds_topic_descriptor_t *runtime;
  CU_ASSERT_EQ_FATAL (dds_create_topic_descriptor (DDS_FIND_SCOPE_LOCAL_DOMAIN, participant, type_info, 0, &runtime), DDS_RETCODE_OK);
  check_mutable_shared_union_key (runtime, false);
  dds_delete_topic_descriptor (runtime);
  dds_free_typeinfo (type_info);
  dds_delete (participant);
#endif
}

CU_Test (ddsc_cdrstream, mutable_key_only_omits_must_understand)
{
  const CdrStreamMutable_newer sample = { .choice = { ._d = 'b', ._u.declared_fields = { .first = 3, .second = 9 } } };
  const struct dds_cdrstream_allocator *alloc = &dds_cdrstream_default_allocator;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamMutable_newer_desc), DDS_RETCODE_OK);
  for (enum dds_cdr_enc_version version = XCDR1; version <= XCDR2; version++)
  {
    dds_ostream_t os;
    dds_ostream_init (&os, alloc, 0, version);
    CU_ASSERT_FATAL (dds_stream_write_key (&os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, alloc, (const char *) &sample, &desc));
    uint32_t actual_size;
    CU_ASSERT_EQ_FATAL (dds_stream_normalize (os.m_buffer, os.m_index, false, version, &desc, true, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ_FATAL (dds_stream_normalize_with_flags (os.m_buffer, os.m_index, false, version, &desc, true,
      DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ (actual_size, os.m_index);
    CdrStreamMutable_newer result = { 0 };
    dds_istream_t is;
    dds_istream_init_well_formed (&is, actual_size, os.m_buffer, version);
    dds_stream_read_key (&is, (char *) &result, alloc, &desc);
    CU_ASSERT_EQ (result.choice._d, sample.choice._d);
    CU_ASSERT_EQ (result.choice._u.declared_fields.first, sample.choice._u.declared_fields.first);
    CU_ASSERT_EQ (result.choice._u.declared_fields.second, 0);
    dds_ostream_fini (&os, alloc);
  }
  dds_cdrstream_desc_fini (&desc, alloc);
}

CU_Test (ddsc_cdrstream, check_mutable_prevent_type_widening_normalize)
{
  const struct {
    const char *name;
    const dds_topic_descriptor_t *topic_desc;
    enum dds_cdr_enc_version xcdr_version;
    enum dds_stream_normalize_result normal_result;
    enum dds_stream_normalize_result strict_result;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "xcdr1-empty", &CdrStreamMutable_t1_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "xcdr1-f1-only", &CdrStreamMutable_t1_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_ERROR, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "xcdr1-complete", &CdrStreamMutable_t1_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(1, 4), 32, 7, PHDR(2, 4), 32, 0, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },
    { "xcdr1-optional-tail-missing", &CdrStreamMutable_optional_mu_tail_desc, XCDR1, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_SUCCESS, CDR(PHDR(1, 4), 32, 7, PHDR(DDS_XCDR1_PL_SHORT_PID_LIST_END, 0)) },

    { "xcdr2-empty", &CdrStreamMutable_t1_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_ERROR, CDR(32, 0) },
    { "xcdr2-f1-only", &CdrStreamMutable_t1_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_ERROR, CDR(DHDR(32, 0x20000001, 32, 7)) },
    { "xcdr2-complete", &CdrStreamMutable_t1_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_SUCCESS, CDR(DHDR(32, 0x20000001, 32, 7, 32, 0x60000002, 32, 0)) },
    { "xcdr2-optional-tail-missing", &CdrStreamMutable_optional_mu_tail_desc, XCDR2, DDS_STREAM_NORMALIZE_SUCCESS, DDS_STREAM_NORMALIZE_SUCCESS, CDR(DHDR(32, 0x20000001, 32, 7)) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf ("running test %s\n", tests[i].name);
    struct dds_cdrstream_desc desc;
    CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, tests[i].topic_desc), DDS_RETCODE_OK);

    uint32_t actual_size = 0;
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    enum dds_stream_normalize_result norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, tests[i].xcdr_version, &desc, false, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, tests[i].normal_result);
    ddsrt_free (cdr);

    actual_size = 0;
    cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    norm_res = dds_stream_normalize_with_flags (cdr, tests[i].cdrsize, false, tests[i].xcdr_version, &desc, false, DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING, &actual_size);
    CU_ASSERT_EQ_FATAL (norm_res, tests[i].strict_result);
    ddsrt_free (cdr);

    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}

/* Construct parameter lists independently of the writer so they can contain
   repeated and reordered members, including members inherited through two bases. */
struct mutable_test_cdr {
  uint32_t data[256];
  uint32_t size;
  bool swap;
};

static void mutable_test_append (struct mutable_test_cdr *cdr, const void *data, uint32_t size)
{
  CU_ASSERT_FATAL (cdr->size + size <= sizeof (cdr->data));
  memcpy ((char *) cdr->data + cdr->size, data, size);
  cdr->size += size;
}

static void mutable_test_u32 (struct mutable_test_cdr *cdr, uint32_t value)
{
  if (cdr->swap)
    value = ddsrt_bswap4u (value);
  mutable_test_append (cdr, &value, sizeof (value));
}

static void mutable_test_u16 (struct mutable_test_cdr *cdr, uint16_t value)
{
  if (cdr->swap)
    value = ddsrt_bswap2u (value);
  mutable_test_append (cdr, &value, sizeof (value));
}

static void mutable_test_delimiter (struct mutable_test_cdr *cdr, uint32_t offset)
{
  uint32_t size = cdr->size - offset - 4;
  cdr->data[offset / 4] = cdr->swap ? ddsrt_bswap4u (size) : size;
}

static void mutable_test_parameter (struct mutable_test_cdr *cdr, enum dds_cdr_enc_version version, uint32_t id)
{
  struct mutable_test_cdr value = { .swap = cdr->swap };
  switch (id)
  {
    case 1: case 8:
      mutable_test_u32 (&value, 4);
      mutable_test_append (&value, "abc", 4);
      break;
    case 2: case 99:
      mutable_test_u32 (&value, 42);
      break;
    case 3:
      for (uint16_t n = 1; n <= 4; n++)
        mutable_test_u16 (&value, n);
      break;
    case 5:
      mutable_test_u32 (&value, 4);
      mutable_test_u16 (&value, 'a');
      mutable_test_u16 (&value, 'b');
      break;
    case 6:
      if (version == XCDR2)
        mutable_test_u32 (&value, 20); // sequence of strings DHEADER
      mutable_test_u32 (&value, 2);
      mutable_test_u32 (&value, 4);
      mutable_test_append (&value, "abc", 4);
      mutable_test_u32 (&value, 4);
      mutable_test_append (&value, "def", 4);
      break;
    default:
      abort ();
  }
  if (version == XCDR1)
  {
    // Use extended headers, as in the OSS-Fuzz reproducer.
    mutable_test_u16 (cdr, DDS_XCDR1_PL_SHORT_PID_EXTENDED);
    mutable_test_u16 (cdr, 8);
    mutable_test_u32 (cdr, id);
    mutable_test_u32 (cdr, value.size);
  }
  else
  {
    mutable_test_u32 (cdr, 0x40000000u | id); // NEXTINT
    mutable_test_u32 (cdr, value.size);
  }
  mutable_test_append (cdr, value.data, value.size);
}

static void mutable_test_input (struct mutable_test_cdr *cdr, enum dds_cdr_enc_version version, bool optional, bool key, uint32_t duplicate)
{
  struct mutable_test_cdr array = { .swap = cdr->swap };
  if (version == XCDR2)
    mutable_test_u32 (&array, 0); // array DHEADER
  for (uint32_t i = 0; i < 2; i++)
  {
    const uint32_t start = array.size;
    if (version == XCDR2)
      mutable_test_u32 (&array, 0); // mutable object DHEADER
    const uint32_t ids[] = { 8, 3, 6, 2, 99, 1, 5 };
    for (uint32_t n = 0; n < sizeof (ids) / sizeof (ids[0]); n++)
      if (!key || (ids[n] != 3 && ids[n] != 8))
        mutable_test_parameter (&array, version, ids[n]);
    // Only repeat within the first object. The same IDs in the second object
    // must remain valid, even when duplicate detection is enabled.
    if (i == 0 && duplicate)
      mutable_test_parameter (&array, version, duplicate);
    if (version == XCDR1)
    {
      mutable_test_u16 (&array, DDS_XCDR1_PL_SHORT_PID_LIST_END);
      mutable_test_u16 (&array, 0);
    }
    else
      mutable_test_delimiter (&array, start);
  }
  if (version == XCDR2)
    mutable_test_delimiter (&array, 0);
  if (optional)
  {
    if (version == XCDR1)
    {
      mutable_test_u16 (cdr, 0);
      mutable_test_u16 (cdr, (uint16_t) array.size);
    }
    else
    {
      const uint8_t present[4] = { 1, 0, 0, 0 }; // presence flag and alignment
      mutable_test_append (cdr, present, sizeof (present));
    }
  }
  mutable_test_append (cdr, array.data, array.size);
  if (!key)
    mutable_test_u32 (cdr, 0); // empty sequence key
}

static size_t mutable_test_allocations;

static void *mutable_test_malloc (size_t size)
{
  mutable_test_allocations++;
  return ddsrt_malloc (size);
}

static void *mutable_test_realloc (void *ptr, size_t size)
{
  CU_ASSERT_FATAL (size > 0);
  if (ptr == NULL)
    mutable_test_allocations++;
  return ddsrt_realloc (ptr, size);
}

static void mutable_test_free (void *ptr)
{
  if (ptr != NULL)
  {
    CU_ASSERT_FATAL (mutable_test_allocations > 0);
    mutable_test_allocations--;
  }
  ddsrt_free (ptr);
}

static const struct dds_cdrstream_allocator mutable_test_allocator = {
  .malloc = mutable_test_malloc, .realloc = mutable_test_realloc, .free = mutable_test_free
};

static void check_mutable_allocations (enum dds_cdr_enc_version version, bool swap, bool optional, bool key, uint32_t duplicate)
{
  tprintf ("XCDR%u swap=%d optional=%d key=%d duplicate=%u\n", version, swap, optional, key, duplicate);
  const dds_topic_descriptor_t *topic = key ? &CdrStreamMutable_allocation_key_sample_desc :
    optional ? &CdrStreamMutable_allocation_optional_sample_desc : &CdrStreamMutable_allocation_sample_desc;
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, topic), DDS_RETCODE_OK);
  struct mutable_test_cdr cdr = { .swap = swap };
  mutable_test_input (&cdr, version, optional, key, duplicate);
  uint32_t actual_size = 0;
  const enum dds_stream_normalize_result expected = duplicate != 0 && duplicate != 99 ? DDS_STREAM_NORMALIZE_ERROR : DDS_STREAM_NORMALIZE_SUCCESS;
  const enum dds_stream_normalize_result result = dds_stream_normalize (cdr.data, cdr.size, swap, version, &desc, key, &actual_size);
  CU_ASSERT_EQ_FATAL (result, expected);
  if (result != DDS_STREAM_NORMALIZE_SUCCESS)
  {
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
    return;
  }
  CU_ASSERT_EQ_FATAL (actual_size, cdr.size);

  // Re-read into populated storage as well as into freshly allocated storage.
  void *sample = ddsrt_calloc (1, desc.size);
  for (uint32_t pass = 0; pass < 2; pass++)
  {
    dds_istream_t is;
    dds_istream_init_well_formed (&is, actual_size, cdr.data, version);
    if (key)
      dds_stream_read_key (&is, sample, &mutable_test_allocator, &desc);
    else
      dds_stream_read_sample (&is, sample, &mutable_test_allocator, &desc);
    CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
    for (uint32_t i = 0; i < 2; i++)
    {
      const CdrStreamMutable_allocation_base *base;
      if (key)
        base = &(*((CdrStreamMutable_allocation_key_sample *) sample)->values)[i];
      else
      {
        CdrStreamMutable_allocation_derived *derived = optional ?
          &(*((CdrStreamMutable_allocation_optional_sample *) sample)->values)[i] :
          &(*((CdrStreamMutable_allocation_sample *) sample)->values)[i];
        base = &derived->parent.parent;
        CU_ASSERT_EQ_FATAL (derived->parent.defaulted, 0);
        CU_ASSERT_FATAL (derived->absent == NULL);
        CU_ASSERT_STREQ_FATAL (derived->derived_text, "abc");
        CU_ASSERT_FATAL (derived->parent.optional_values != NULL);
        for (uint32_t j = 0; j < 4; j++)
          CU_ASSERT_EQ_FATAL ((*derived->parent.optional_values)[j / 2][j % 2], (int16_t) (j + 1));
        if (pass == 0)
        {
          // The next read must restore the default and free the absent optional.
          derived->parent.defaulted = 99;
          derived->absent = mutable_test_malloc (sizeof (*derived->absent));
          *derived->absent = 99;
        }
      }
      CU_ASSERT_STREQ_FATAL (base->text, "abc");
      CU_ASSERT_FATAL (base->number != NULL);
      CU_ASSERT_EQ_FATAL (*base->number, 42);
      CU_ASSERT_EQ_FATAL (wcscmp (base->wide, L"ab"), 0);
      CU_ASSERT_EQ_FATAL (base->strings._length, 2);
      CU_ASSERT_STREQ_FATAL (base->strings._buffer[0], "abc");
      CU_ASSERT_STREQ_FATAL (base->strings._buffer[1], "def");
    }
  }

  // Compare each extraction path with serialization of the checked sample.
  dds_ostream_t expected_key;
  dds_ostream_init (&expected_key, &dds_cdrstream_default_allocator, 0, version);
  CU_ASSERT_FATAL (dds_stream_write_key (&expected_key, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, sample, &desc));
  dds_ostreamBE_t expected_be;
  dds_ostreamBE_init (&expected_be, &dds_cdrstream_default_allocator, 0, version);
  CU_ASSERT_FATAL (dds_stream_write_keyBE (&expected_be, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &dds_cdrstream_default_allocator, sample, &desc));
  dds_stream_free_sample (sample, &mutable_test_allocator, desc.ops.ops);
  ddsrt_free (sample);
  CU_ASSERT_EQ_FATAL (mutable_test_allocations, 0);

  for (uint32_t be = 0; be < 2; be++)
  {
    dds_istream_t is;
    dds_istream_init_well_formed (&is, actual_size, cdr.data, version);
    dds_ostreamBE_t os;
    dds_ostreamBE_init (&os, &mutable_test_allocator, 0, version);
    if (key && be)
      dds_stream_extract_keyBE_from_key (&is, &os, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &mutable_test_allocator, &desc);
    else if (key)
      dds_stream_extract_key_from_key (&is, &os.x, DDS_CDR_KEY_SERIALIZATION_SAMPLE, &mutable_test_allocator, &desc);
    else if (be)
      CU_ASSERT_FATAL (dds_stream_extract_keyBE_from_data (&is, &os, &mutable_test_allocator, &desc));
    else
      CU_ASSERT_FATAL (dds_stream_extract_key_from_data (&is, &os.x, &mutable_test_allocator, &desc));
    CU_ASSERT_EQ_FATAL (is.m_index, actual_size);
    const dds_ostream_t *ref = be ? &expected_be.x : &expected_key;
    CU_ASSERT_MEMEQ_FATAL (os.x.m_buffer, os.x.m_index, ref->m_buffer, ref->m_index);
    dds_ostreamBE_fini (&os, &mutable_test_allocator);
    CU_ASSERT_EQ_FATAL (mutable_test_allocations, 0);
  }
  dds_ostreamBE_fini (&expected_be, &dds_cdrstream_default_allocator);
  dds_ostream_fini (&expected_key, &dds_cdrstream_default_allocator);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, mutable_member_allocations)
{
  const uint32_t duplicates[] = { 0, 1, 2, 3, 5, 6, 8, 99 };
  const enum dds_cdr_enc_version versions[] = { XCDR1, XCDR2 };
  for (uint32_t v = 0; v < 2; v++)
    for (uint32_t swap = 0; swap < 2; swap++)
      for (uint32_t kind = 0; kind < 3; kind++)
        for (uint32_t d = 0; d < sizeof (duplicates) / sizeof (duplicates[0]); d++)
          if (kind != 2 || (duplicates[d] != 3 && duplicates[d] != 8))
            check_mutable_allocations (versions[v], swap != 0, kind == 1, kind == 2, duplicates[d]);
}

CU_Test (ddsc_cdrstream, check_mutable_member_limit_descriptor_init)
{
  // Check the last bitmap bit and rejection one past it, also when the count
  // is split across a base and a derived type or reached in a nested type.
  for (uint32_t nmembers = 512; nmembers <= 513; nmembers++)
    for (uint32_t inherited = 0; inherited < 2; inherited++)
      for (uint32_t nested = 0; nested < 2; nested++)
      {
        const uint32_t nbase = inherited ? 256 : 0;
        const uint32_t nderived = nmembers - nbase;
        const uint32_t root = nested ? 5 : 0;
        const uint32_t base = root + 2 + 2 * (nderived + inherited);
        const uint32_t members = base + (inherited ? 2 + 2 * nbase : 0);
        const uint32_t nops = members + 3 * nmembers;
        uint32_t *ops = ddsrt_calloc (nops, sizeof (*ops));
        if (nested)
        {
          ops[0] = DDS_OP_ADR | DDS_OP_FLAG_EXT | DDS_OP_TYPE_EXT;
          ops[2] = (4u << 16) | root;
          ops[3] = nmembers * sizeof (uint32_t);
          ops[4] = DDS_OP_RTS;
        }
        ops[root] = DDS_OP_PLC;
        if (inherited)
        {
          ops[root + 1] = DDS_OP_PLM | (DDS_OP_FLAG_BASE << 16) | (base - root - 1);
          ops[base] = DDS_OP_PLC;
          ops[base + 1 + 2 * nbase] = DDS_OP_RTS;
        }
        ops[root + 1 + 2 * (nderived + inherited)] = DDS_OP_RTS;
        for (uint32_t n = 0; n < nmembers; n++)
        {
          const uint32_t plm = n < nbase ? base + 1 + 2 * n : root + 1 + 2 * (inherited + n - nbase);
          const uint32_t adr = members + 3 * n;
          ops[plm] = DDS_OP_PLM | (adr - plm);
          ops[plm + 1] = 0x10000u + n;
          ops[adr] = DDS_OP_ADR | DDS_OP_TYPE_4BY;
          ops[adr + 1] = n * sizeof (uint32_t);
          ops[adr + 2] = DDS_OP_RTS;
        }
        struct dds_cdrstream_desc desc;
        const dds_return_t ret = dds_cdrstream_desc_init_with_nops (&desc, &dds_cdrstream_default_allocator,
          nested ? sizeof (void *) : nmembers * sizeof (uint32_t), nested ? dds_alignof (void *) : dds_alignof (uint32_t), 0, ops, nops, NULL, 0);
        CU_ASSERT_EQ_FATAL (ret, nmembers == 512 ? DDS_RETCODE_OK : DDS_RETCODE_BAD_PARAMETER);
        if (ret == DDS_RETCODE_OK)
        {
          const uint32_t slots[] = { 31, 32, 255, 256, 511 };
          const enum dds_cdr_enc_version versions[] = { XCDR1, XCDR2 };
          for (uint32_t v = 0; v < 2; v++)
            for (uint32_t s = 0; s < sizeof (slots) / sizeof (slots[0]); s++)
              for (uint32_t repeat = 0; repeat < 2; repeat++)
              {
                struct mutable_test_cdr cdr = { 0 };
                if (versions[v] == XCDR2)
                  mutable_test_u32 (&cdr, 0);
                for (uint32_t i = 0; i <= repeat; i++)
                {
                  if (versions[v] == XCDR1)
                  {
                    mutable_test_u16 (&cdr, DDS_XCDR1_PL_SHORT_PID_EXTENDED);
                    mutable_test_u16 (&cdr, 8);
                    mutable_test_u32 (&cdr, 0x10000u + slots[s]);
                    mutable_test_u32 (&cdr, 4);
                  }
                  else
                    mutable_test_u32 (&cdr, 0x20010000u + slots[s]);
                  mutable_test_u32 (&cdr, 42);
                }
                if (versions[v] == XCDR1)
                {
                  mutable_test_u16 (&cdr, DDS_XCDR1_PL_SHORT_PID_LIST_END);
                  mutable_test_u16 (&cdr, 0);
                }
                else
                  mutable_test_delimiter (&cdr, 0);
                uint32_t actual_size;
                const enum dds_stream_normalize_result expected = repeat ? DDS_STREAM_NORMALIZE_ERROR : DDS_STREAM_NORMALIZE_SUCCESS;
                CU_ASSERT_EQ_FATAL (dds_stream_normalize (cdr.data, cdr.size, false, versions[v], &desc, false, &actual_size), expected);
              }
          dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
        }
        ddsrt_free (ops);
      }
}


CU_Test (ddsc_cdrstream, check_wstring_normalize)
{
  // all illegal inputs, no need to worry much about unbounded/bounded, arrays or sequences:
  // they all pass through the same functions, so "t2" suffices
  const struct {
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { CDR(32,2) }, // insufficient data
    { CDR(32,1, 8,0, 8,0,8,0,8,0, 32,0) }, // odd length
    { CDR(32,2, 16,0xc800, PAD2, 32,0) }, // unpaired surrogate
    { CDR(32,2, 16,0xefff, PAD2, 32,0) }, // unpaired
    { CDR(32,4, 16,0xc800, 16,0xc800, 32,0) }, // unpaired
    { CDR(32,4, 16,0xe000, 16,0xe000, 32,0) }, // unpaired
    { CDR(32,4, 16,0xc800, 16,0xe000, 32,0) }, // wrong order
    { CDR(WSTR('a','b'), WSTR('a','b')) } // oversize bounded string
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    tprintf("running test %"PRIu32" \n", i);
    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamWstring_t2_desc);
    assert (desc.ops.ops);
    dds_ostream_t os;
    dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, DDSI_RTPS_CDR_ENC_VERSION_2);
    uint32_t act_size;
    void *cdr = ddsrt_memdup (tests[i].cdr, tests[i].cdrsize);
    const enum dds_stream_normalize_result norm_res = dds_stream_normalize (cdr, tests[i].cdrsize, false, DDSI_RTPS_CDR_ENC_VERSION_2, &desc, false, &act_size);
    const bool nok = norm_res == DDS_STREAM_NORMALIZE_SUCCESS;
    CU_ASSERT_FATAL (!nok);
    ddsrt_free (cdr);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}

static void run_test_normalize (
    const dds_topic_descriptor_t *tdesc, const uint8_t *cdr, uint32_t cdrsize,
    enum dds_cdr_enc_version xcdr_version, bool valid, uint32_t flags, uint32_t *act_size)
{
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, tdesc), DDS_RETCODE_OK);
  assert (desc.ops.ops);
  uint8_t empty = 0;
  void *cdr_copy = cdrsize ? ddsrt_memdup (cdr, cdrsize) : &empty;
  const enum dds_stream_normalize_result norm_res =
    dds_stream_normalize_with_flags (cdr_copy, cdrsize, false, xcdr_version, &desc, false, flags, act_size);
  const bool res = norm_res == DDS_STREAM_NORMALIZE_SUCCESS;
  CU_ASSERT_EQ_FATAL (res, valid);
  if (cdrsize)
    ddsrt_free (cdr_copy);
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

static void run_test_xcdr1_normalize (const dds_topic_descriptor_t *tdesc, const uint8_t *cdr, uint32_t cdrsize, bool valid, uint32_t *act_size)
{
  run_test_normalize (tdesc, cdr, cdrsize, DDSI_RTPS_CDR_ENC_VERSION_1, valid, DDS_STREAM_NORMALIZE_FLAG_NONE, act_size);
}

static void run_test_xcdr2_normalize (const dds_topic_descriptor_t *tdesc, const uint8_t *cdr, uint32_t cdrsize, bool valid, uint32_t *act_size)
{
  run_test_normalize (tdesc, cdr, cdrsize, DDSI_RTPS_CDR_ENC_VERSION_2, valid, DDS_STREAM_NORMALIZE_FLAG_NONE, act_size);
}

#define D(n) (&CdrStreamParamHeader_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_xcdr1_param_normalize)
{
  const struct {
    const dds_topic_descriptor_t *desc;
    bool valid;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { D(t1), false, CDR(PHDR(0, 4), 8,1) },    // insufficient data (len 4 in header, 1 byte present)
    { D(t1), false, CDR(PHDR(1, 4), 32,1) },   // incorrect member id 1 (should be 0)
    { D(t1), false, CDR(PHDR(0, 2), 16,1) },   // incorrect member length (member is int32)
    { D(t1), true,  CDR(PHDR(0, 4), 32,1) },   // valid, present
    { D(t1), true,  CDR(PHDR(0, 0)) },         // valid, not present

    { D(t1), false, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_EXTENDED, 6), 32,0, 32,4, 32,1) },   // extended header: incorrect slen for extended header (should be 8)
    { D(t1), true, CDR(PHDR(DDS_XCDR1_PL_SHORT_PID_EXTENDED, 8), 32,0, 32,4, 32,1) },   // extended header: MU flag missing
    { D(t1), true, CDR(PHDR(DDS_XCDR1_PL_SHORT_FLAG_MU | DDS_XCDR1_PL_SHORT_PID_EXTENDED, 8), 32,0, 32,4, 32,1) },   // extended header: MU flag present
    { D(t1), false, CDR(PHDR_EXT(1, 4), 32,1) },   // extended header: incorrect member id
    { D(t1), false, CDR(PHDR_EXT(1, 2), 16,1) },   // extended header: incorrect member length
    { D(t1), true,  CDR(PHDR_EXT(0, 4), 32,1) },   // extended header: valid, present
    { D(t1), true,  CDR(PHDR_EXT(0, 0)) },          // extended header: valid, not present

    { D(t2), true,  CDR(PHDR(321, 1), 8,1, PAD3, PHDR(123, 4), 32,1 ) },       // valid, present
    { D(t2), true,  CDR(PHDR(321, 0),            PHDR(123, 4), 32,1 ) },       // valid, not-present/present
    { D(t2), false, CDR(PHDR(321, 0),            PHDR(124, 0) ) },             // invalid, incorrect member id
    { D(t2), true,  CDR(PHDR(321, 1), 8,1, PAD3, PHDR_EXT(123, 4), 32,1 ) },   // valid, short/extended header, present
    { D(t2), true,  CDR(PHDR_EXT(321, 0),        PHDR_EXT(123, 0) ) },         // valid, extended header, not-present
    { D(t2), false, CDR(PHDR(321, 0),            PHDR(DDS_XCDR1_PL_SHORT_FLAG_IMPL_EXT | DDS_XCDR1_PL_SHORT_PID_EXTENDED, 8), 32,123, 32,4, 32,1) },   // invalid extended header: impl_ext flag set

    { D(t3), true,  CDR(PHDR(10, 1), 8,1, PAD3, PHDR(99, 9), 32,5, 8,'a', 8,'b', 8,'c', 8,'d', 8,'\0', PAD3, PHDR(100, 8), 64,1) },          // valid, present
    { D(t3), true,  CDR(PHDR_EXT(10, 1), 8,1, PAD3, PHDR_EXT(99, 9), 32,5, 8,'a', 8,'b', 8,'c', 8,'d', 8,'\0', PAD3, PHDR(100, 8), 64,1) },  // valid, short/extended header, present
    { D(t3), false, CDR(PHDR_EXT(10, 5), 8,1, PAD3, PHDR(99, 0), PHDR(100,8), 64,1) },                                                       // incorrect length, present/not-present
    { D(t3), false, CDR(PHDR_EXT(10, 0), PHDR(99, 0), PHDR(100,5), 64,1) }                                                                  // incorrect length, present/not-present
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t act_size;
    tprintf("running test %"PRIu32" for type %s\n", i, tests[i].desc->m_typename);
    run_test_xcdr1_normalize (tests[i].desc, tests[i].cdr, tests[i].cdrsize, tests[i].valid, &act_size);
    if (tests[i].valid)
      CU_ASSERT_EQ_FATAL (tests[i].cdrsize, act_size);
  }
}
#undef D

#define D(n) (&CdrStreamAppendable_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_xcdr1_appendable_normalize)
{
  static const uint8_t empty_cdr[] = { 0 };
  const struct {
    const dds_topic_descriptor_t *desc;
    bool normalize_valid;
    int32_t dsize;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { D(a1), true, 0,  CDR(32,1, 32,2) },         // valid
    { D(a1), true, 0,  CDR(32,1, 32,2, 32,3) },   // valid, 1 extra member in CDR
    { D(a1), true, 0,  CDR(32,1) },               // valid, 1 member missing in CDR
    { D(a1), false, 0, 0, empty_cdr },             // invalid, no members consumed
    { D(a1_key), true, 0, CDR(32,1) },             // valid, keyed member present
    { D(a1_key), false, 0, 0, empty_cdr },         // invalid, no keyed member consumed
    { D(narrow), true, 0, CDR(32,1) },             // valid, narrow type
    { D(wide), true, 0, CDR(32,1) },               // valid, narrow type widened to wide
    { D(key_tail), false, 0, CDR(32,1) },           // invalid, key member missing in CDR
    { D(key_tail), true, 0, CDR(32,1, 32,2) },      // valid, key member present
    { D(mu_tail), false, 0, CDR(32,1) },            // invalid, non-optional must-understand member missing in CDR
    { D(mu_tail), true, 0, CDR(32,1, 32,2) },       // valid, must-understand member present
    { D(optional_mu_tail), false, 0, 0, empty_cdr }, // invalid, no members consumed
    { D(optional_mu_tail), true, 0, CDR(32,1) },    // valid, optional must-understand member missing in CDR

    { D(f1), true,  0, CDR(32,1, 32,2) },         // valid
    { D(f1), true,  4, CDR(32,1, 32,2, 32,3) },   // too much data in CDR, normalize succeeds, but actual size differs from CDR size
    { D(f1), false, 0, CDR(32,1) },               // insufficient data in CDR

    { D(a2), true, 0,  CDR(32,1, PHDR(1, 4), 32,2, 32,3) },     // valid, 1 extra member in CDR
    { D(a2), true, 0,  CDR(32,1, PHDR(1, 0), 32,3) },           // valid, 1 extra member in CDR after not-present optional
    { D(a2), true, 0,  CDR(32,1) },                             // valid, optional member missing in CDR
    { D(a2), true, 0,  CDR(32,1, PHDR(1, 0), PHDR(2, 0)) },     // valid, 1 extra optional member in CDR after not-present optional
    { D(a2), true, 0,  CDR(32,1, PHDR_EXT(1, 4), 32,1, PHDR_EXT(2, 8), 64,1) },  // valid, 1 extra optional member in CDR after not-present optional, with extended headers

    { D(a3), true, 0,  CDR(32,1, PHDR(1, 8), 32,2, 32,3) },               // valid
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 8), 32,2, 32,3, 32,4) },         // valid, 1 extra member for type a3
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 12), 32,2, 32,3, 32,4) },        // valid, 1 extra member for type a3_1
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 12), 32,2, 32,3, 32,4, 32,5) },  // valid, 1 extra member for type a3 and a3_1
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 4), 32,2) },                     // valid, 1 member missing for a3_1
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 0), 32,2) },                     // valid, m2 not present, extra member for a3
    { D(a3), true, 0,  CDR(32,1, PHDR(1, 24), 32,2, 32,3, PHDR_EXT(1, 4), 32,4) },  // valid, extra optional member for a3_1
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t act_size;
    tprintf("running test %"PRIu32" for type %s\n", i, tests[i].desc->m_typename);
    run_test_xcdr1_normalize (tests[i].desc, tests[i].cdr, tests[i].cdrsize, tests[i].normalize_valid, &act_size);
    if (tests[i].normalize_valid)
      CU_ASSERT_EQ_FATAL (tests[i].cdrsize, (uint32_t) ((int32_t) act_size + tests[i].dsize));
  }
}
#undef D

#define D(n) (&CdrStreamAppendable_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_xcdr2_appendable_normalize)
{
  static const uint8_t empty_cdr[] = { 0 };
  const struct {
    const dds_topic_descriptor_t *desc;
    bool normalize_valid;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { D(a1), false, 0, empty_cdr },                   // invalid, missing DHEADER
    { D(a1), false, CDR(32,0) },                      // invalid, zero DHEADER and no members consumed
    { D(a1_key), false, CDR(32,0) },                  // invalid, zero DHEADER and no keyed member consumed
    { D(a1_key), true, CDR(DHDR(32,1)) },             // valid, keyed member present
    { D(narrow), true, CDR(DHDR(32,1)) },             // valid, narrow type
    { D(wide), true, CDR(DHDR(32,1)) },               // valid, narrow type widened to wide
    { D(key_tail), false, CDR(DHDR(32,1)) },           // invalid, key member missing in CDR
    { D(key_tail), true, CDR(DHDR(32,1, 32,2)) },      // valid, key member present
    { D(mu_tail), false, CDR(DHDR(32,1)) },            // invalid, non-optional must-understand member missing in CDR
    { D(mu_tail), true, CDR(DHDR(32,1, 32,2)) },       // valid, must-understand member present
    { D(optional_mu_tail), false, CDR(32,0) },         // invalid, zero DHEADER and no members consumed
    { D(optional_mu_tail), true, CDR(DHDR(32,1)) },    // valid, optional must-understand member missing in CDR
    { D(a1), true, CDR(DHDR(32,1)) },                 // valid, 1 member missing in CDR
    { D(a1), true, CDR(DHDR(32,1, 32,2)) },           // valid
    { D(a1), true, CDR(DHDR(32,1, 32,2, 32,3)) }      // valid, 1 extra member in CDR
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t act_size;
    tprintf("running test %"PRIu32" for type %s\n", i, tests[i].desc->m_typename);
    run_test_xcdr2_normalize (tests[i].desc, tests[i].cdr, tests[i].cdrsize, tests[i].normalize_valid, &act_size);
    if (tests[i].normalize_valid)
      CU_ASSERT_EQ_FATAL (tests[i].cdrsize, act_size);
  }
}
#undef D

// Regression coverage for the bounded-string schema in issue #2432.
// A missing first required member is invalid, but an appendable writer may
// legitimately have fewer trailing members than the reader.
CU_Test (ddsc_cdrstream, check_appendable_zero_payload_bounded_string)
{
  static const uint8_t empty_cdr[] = { 0 };
  const struct {
    enum dds_cdr_enc_version version;
    bool valid;
    uint32_t size;
    const uint8_t *cdr;
  } tests[] = {
    { XCDR1, false, 0, empty_cdr },
    { XCDR1, true, CDR(32,7) },
    { XCDR1, true, CDR(32,7, STR0) },
    { XCDR1, true, CDR(32,7, STR('x')) },
    { XCDR1, false, CDR(32,7, 32,2, 8,'x') },
    { XCDR2, false, 0, empty_cdr },
    { XCDR2, false, CDR(32,0) },
    { XCDR2, true, CDR(DHDR(32,7)) },
    { XCDR2, true, CDR(DHDR(32,7, STR0)) },
    { XCDR2, true, CDR(DHDR(32,7, STR('x'))) },
    { XCDR2, false, CDR(DHDR(32,7, 32,2, 8,'x')) }
  };
  for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t actual_size = 0;
    run_test_normalize (&CdrStreamAppendable_bounded_string_desc,
                        tests[i].cdr, tests[i].size, tests[i].version,
                        tests[i].valid, DDS_STREAM_NORMALIZE_FLAG_NONE,
                        &actual_size);
    if (tests[i].valid)
      CU_ASSERT_EQ_FATAL (actual_size, tests[i].size);
  }
}

#define D(n) (&CdrStreamAppendable_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_appendable_prevent_type_widening_normalize)
{
  const struct {
    const char *name;
    const dds_topic_descriptor_t *desc;
    enum dds_cdr_enc_version xcdr_version;
    bool normal_valid;
    bool strict_valid;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "xcdr1-wide-missing-tail", D(wide), XCDR1, true, false, CDR(32,1) },
    { "xcdr1-wide-complete", D(wide), XCDR1, true, true, CDR(32,1, 32,2) },
    { "xcdr1-optional-missing", D(a2), XCDR1, true, false, CDR(32,1) },
    { "xcdr1-optional-absent", D(a2), XCDR1, true, true, CDR(32,1, PHDR(1, 0)) },
    { "xcdr2-wide-missing-tail", D(wide), XCDR2, true, false, CDR(DHDR(32,1)) },
    { "xcdr2-wide-complete", D(wide), XCDR2, true, true, CDR(DHDR(32,1, 32,2)) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t act_size;
    tprintf ("running test %s for type %s\n", tests[i].name, tests[i].desc->m_typename);
    run_test_normalize (tests[i].desc, tests[i].cdr, tests[i].cdrsize, tests[i].xcdr_version, tests[i].normal_valid, DDS_STREAM_NORMALIZE_FLAG_NONE, &act_size);
    run_test_normalize (tests[i].desc, tests[i].cdr, tests[i].cdrsize, tests[i].xcdr_version, tests[i].strict_valid, DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING, &act_size);
  }
}
#undef D

#define D(n) (&CdrStreamAppendable_ ## n ## _desc)
CU_Test (ddsc_cdrstream, check_require_full_consumption_normalize)
{
  // Regression coverage for issue #2453: a payload in which the length of a
  // bounded sequence is zero while the serialized elements are still present.
  // Octets beyond the extent of the reader's type are indistinguishable from
  // the serialized form of a different but assignable type, so they are
  // accepted by default; a reader that knows no type coercion is allowed can
  // ask for them to be rejected.
  const struct {
    const char *name;
    enum dds_cdr_enc_version xcdr_version;
    bool normal_valid;
    bool strict_valid;
    bool normal_consumes_all;
    uint32_t cdrsize;
    const uint8_t *cdr;
  } tests[] = {
    { "complete", XCDR1, true, true, true,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,3, 32,63, 32,64, 32,65) },
    { "seq-len-zero-with-tail", XCDR1, true, false, false,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,0, 32,63, 32,64, 32,65) },
    { "trailing-octets", XCDR1, true, false, false,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,3, 32,63, 32,64, 32,65, 32,0) },
    { "seq-truncated", XCDR1, false, false, false,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,3, 32,63) },
    { "complete", XCDR2, true, true, true,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,3, 32,63, 32,64, 32,65) },
    { "seq-len-zero-with-tail", XCDR2, true, false, false,
      CDR(STR('o','c','k','g','k','n','z','e'), PAD3, 32,0, 32,63, 32,64, 32,65) }
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    uint32_t act_size = 0;
    tprintf ("running test %"PRIu32" %s for type %s\n", i, tests[i].name, D(bounded_seq)->m_typename);
    run_test_normalize (D(bounded_seq), tests[i].cdr, tests[i].cdrsize, tests[i].xcdr_version,
                        tests[i].normal_valid, DDS_STREAM_NORMALIZE_FLAG_NONE, &act_size);
    if (tests[i].normal_valid && tests[i].normal_consumes_all)
      CU_ASSERT_EQ_FATAL (act_size, tests[i].cdrsize);
    run_test_normalize (D(bounded_seq), tests[i].cdr, tests[i].cdrsize, tests[i].xcdr_version,
                        tests[i].strict_valid, DDS_STREAM_NORMALIZE_FLAG_REQUIRE_FULL_CONSUMPTION, &act_size);
    if (tests[i].strict_valid)
      CU_ASSERT_EQ_FATAL (act_size, tests[i].cdrsize);
  }
}
#undef D


static bool eq_CdrStreamTryconstruct_t1 (const void *va, const void *vb)
{
  const CdrStreamTryconstruct_t1 *a = va;
  const CdrStreamTryconstruct_t1 *b = vb;
  return a->f1 == b->f1 && a->f2 == b->f2 && a->f3 == b->f3 && strcmp (a->f4, b->f4) == 0;
}

static bool eq_CdrStreamTryconstruct_t2 (const void *va, const void *vb)
{
  const CdrStreamTryconstruct_t2 *a = va;
  const CdrStreamTryconstruct_t2 *b = vb;
  return strcmp (a->f1, b->f1) == 0 && strcmp (a->f2, b->f2) == 0 && strcmp (a->f3, b->f3) == 0 && strcmp (a->f4, b->f4) == 0;
}

static bool eq_CdrStreamTryconstruct_t3 (const void *va, const void *vb)
{
  const CdrStreamTryconstruct_t3 *a = va;
  const CdrStreamTryconstruct_t3 *b = vb;
  return wcscmp (a->f1, b->f1) == 0 && wcscmp (a->f2, b->f2) == 0 && wcscmp (a->f3, b->f3) == 0 && wcscmp (a->f4, b->f4) == 0;
}

CU_Test (ddsc_cdrstream, wstring_byte_order)
{
  // Three bounded strings followed by an unbounded string. U+1F680 uses
  // the UTF-16 surrogate pair D83D DE80 on the wire.
  const CdrStreamTryconstruct_t3 sample = { L"\u03a9", L"\U0001f680", L"", L"\u03a9\U0001f680" };
  static const uint8_t expected[2][30] = {
    { 2,0,0,0, 0xa9,0x03, 0,0, 4,0,0,0, 0x3d,0xd8,0x80,0xde, 0,0,0,0,
      6,0,0,0, 0xa9,0x03,0x3d,0xd8,0x80,0xde },
    { 0,0,0,2, 0x03,0xa9, 0,0, 0,0,0,4, 0xd8,0x3d,0xde,0x80, 0,0,0,0,
      0,0,0,6, 0x03,0xa9,0xd8,0x3d,0xde,0x80 }
  };
  struct dds_cdrstream_desc desc;
  CU_ASSERT_EQ_FATAL (dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamTryconstruct_t3_desc), DDS_RETCODE_OK);
  const enum dds_cdr_enc_version versions[] = { XCDR1, XCDR2 };
  for (size_t v = 0; v < sizeof (versions) / sizeof (versions[0]); v++)
  {
    dds_ostreamLE_t le;
    dds_ostreamBE_t be;
    dds_ostreamLE_init (&le, &dds_cdrstream_default_allocator, 0, versions[v]);
    dds_ostreamBE_init (&be, &dds_cdrstream_default_allocator, 0, versions[v]);
    CU_ASSERT_FATAL (dds_stream_write_sampleLE (&le, &dds_cdrstream_default_allocator, &sample, &desc));
    CU_ASSERT_FATAL (dds_stream_write_sampleBE (&be, &dds_cdrstream_default_allocator, &sample, &desc));
    dds_ostream_t * const streams[] = { &le.x, &be.x };
    for (size_t i = 0; i < sizeof (streams) / sizeof (streams[0]); i++)
    {
      dds_ostream_t *os = streams[i];
      CU_ASSERT_MEMEQ (os->m_buffer, os->m_index, expected[i], sizeof (expected[i]));
      const bool swap = i == 0 ? DDSRT_ENDIAN == DDSRT_BIG_ENDIAN : DDSRT_ENDIAN == DDSRT_LITTLE_ENDIAN;
      dds_istream_t is;
      uint32_t actual_size;
      CU_ASSERT_EQ_FATAL (dds_stream_normalize_to_istream (&is, os->m_buffer, os->m_index, swap,
        versions[v], &desc, false, &actual_size), DDS_STREAM_NORMALIZE_SUCCESS);
      CU_ASSERT_EQ_FATAL (actual_size, os->m_index);
      CdrStreamTryconstruct_t3 decoded = { 0 };
      dds_stream_read_sample (&is, &decoded, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT (eq_CdrStreamTryconstruct_t3 (&sample, &decoded));
      dds_stream_free_sample (&decoded, &dds_cdrstream_default_allocator, desc.ops.ops);
    }
    dds_ostreamBE_fini (&be, &dds_cdrstream_default_allocator);
    dds_ostreamLE_fini (&le, &dds_cdrstream_default_allocator);
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

static bool eq_CdrStreamTryconstruct_t456 (const void *va, const void *vb)
{
  // t4, t5, t6 are the same except for try construct
  const CdrStreamTryconstruct_t4 *a = va;
  const CdrStreamTryconstruct_t4 *b = vb;
  if (a->f1._length != b->f1._length)
    return false;
  if (a->f1._length > 0 && memcmp (a->f1._buffer, b->f1._buffer, a->f1._length) != 0)
    return false;
  if (a->f2._length != b->f2._length)
    return false;
  if (a->f2._length > 0 && memcmp (a->f2._buffer, b->f2._buffer, a->f2._length) != 0)
    return false;
  if (a->f3._length != b->f3._length)
    return false;
  for (size_t i = 0; i < a->f3._length; i++)
    if (strcmp (a->f3._buffer[i], b->f3._buffer[i]) != 0)
      return false;
  if (a->f4._length != b->f4._length)
    return false;
  for (size_t i = 0; i < a->f4._length; i++)
    if (strcmp (a->f4._buffer[i], b->f4._buffer[i]) != 0)
      return false;
  if (a->f5._length != b->f5._length)
    return false;
  for (size_t i = 0; i < a->f5._length; i++)
    if (strcmp (a->f5._buffer[i], b->f5._buffer[i]) != 0)
      return false;
  if (strcmp (a->f6, b->f6) != 0)
    return false;
  return true;
}

static bool eq_CdrStreamTryconstruct_t4 (const void *va, const void *vb)
{
  return eq_CdrStreamTryconstruct_t456 (va, vb);
}

static bool eq_CdrStreamTryconstruct_t5 (const void *va, const void *vb)
{
  return eq_CdrStreamTryconstruct_t456 (va, vb);
}

static bool eq_CdrStreamTryconstruct_t6 (const void *va, const void *vb)
{
  return eq_CdrStreamTryconstruct_t456 (va, vb);
}

static bool eq_CdrStreamTryconstruct_t8 (const void *va, const void *vb)
{
  const CdrStreamTryconstruct_t8 *a = va;
  const CdrStreamTryconstruct_t8 *b = vb;
  return a->f1 == b->f1 && a->f2 == b->f2 && a->f3 == b->f3 && a->f4 == b->f4 && strcmp (a->f5, b->f5) == 0;
}

#define D(n) (&CdrStreamTryconstruct_##n##_desc), eq_CdrStreamTryconstruct_##n
#define X(n, ...) (&(CdrStreamTryconstruct_##n){ __VA_ARGS__ })
#define X_ERROR ((const void *) 1)
#define X_DISCARD ((const void *) 2)
#define ena2 CdrStreamTryconstruct_ena2
#define E1a CdrStreamTryconstruct_E1a
#define E2a CdrStreamTryconstruct_E2a
typedef char str3[4];

static dds_istream_t normalize_to_istream_poison_stream (void)
{
  static const unsigned char sentinel;
  return (dds_istream_t) {
    .m_buffer = &sentinel,
    .m_size = UINT32_MAX,
    .m_index = UINT32_MAX,
    .m_xcdr_version = XCDR1
  };
}

static void assert_normalize_to_istream_empty_stream (const dds_istream_t *is, enum dds_cdr_enc_version xcdr_version)
{
  CU_ASSERT_FATAL (is->m_buffer == NULL);
  CU_ASSERT_EQ_FATAL (is->m_size, 0);
  CU_ASSERT_EQ_FATAL (is->m_index, 0);
  CU_ASSERT_EQ_FATAL (is->m_xcdr_version, xcdr_version);
}

static void assert_normalize_to_istream_t1_xcdr (dds_istream_t *is, const unsigned char *buffer, uint32_t size, const struct dds_cdrstream_desc *desc)
{
  CU_ASSERT_FATAL (is->m_buffer == buffer);
  CU_ASSERT_EQ_FATAL (is->m_size, size);
  CU_ASSERT_EQ_FATAL (is->m_index, 0);
  CU_ASSERT_EQ_FATAL (is->m_xcdr_version, XCDR2);

  CdrStreamTryconstruct_t1 sample = { 0 };
  dds_stream_read_sample (is, &sample, &dds_cdrstream_default_allocator, desc);
  CU_ASSERT_EQ_FATAL (is->m_index, is->m_size);
  CU_ASSERT_EQ_FATAL (sample.f1, CdrStreamTryconstruct_E1f);
  CU_ASSERT_EQ_FATAL (sample.f2, CdrStreamTryconstruct_E1a);
  CU_ASSERT_EQ_FATAL (sample.f3, CdrStreamTryconstruct_E1a);
  CU_ASSERT_FATAL (strcmp (sample.f4, "1a") == 0);
  dds_stream_free_sample (&sample, &dds_cdrstream_default_allocator, desc->ops.ops);
}

CU_Test (ddsc_cdrstream, tryconstruct)
{
  const struct test {
    const struct dds_topic_descriptor *desc;
    bool (*eq) (const void *va, const void *vb);
    const void *expected;
    uint32_t xcdr2size;
    const uint8_t *xcdr2;
  } tests[] = {
    { D(t1), X(t1, 0,0,0,"1a"), CDR(32,0, 32,0, 32,0, STR('1','a')) },
    { D(t1), X_ERROR, CDR(32,2, 32,0, 32,0, STR('1','b')) },
    { D(t1), X_DISCARD, CDR(32,0, 32,2, 32,0, STR('1','c')) },
    { D(t1), X(t1, 0,0,0,"1d"), CDR(32,0, 32,0, 32,2, STR('1','d')) },
    // r2
    { D(t2), X(t2, "a","b","c","2a"), CDR(STR('a'), PAD2, STR('b'), PAD2, STR('c'), PAD2, STR('2','a')) },
    { D(t2), X_DISCARD, CDR(STR('a','b','c','d'), PAD3, STR('e'), PAD2, STR('f'), PAD2, STR('2','b')) },
    { D(t2), X(t2, "a","bcd","f","2c"), CDR(STR('a'), PAD2, STR('b','c','d','e'), PAD3, STR('f'), PAD2, STR('2','c')) },
    { D(t2), X(t2, "a","b","","2d"), CDR(STR('a'), PAD2, STR('b'), PAD2, STR ('c','d','e','f'), PAD3, STR('2','d')) },
    // t3
    { D(t3), X(t3, L"a",L"b",L"c",L"3a"), CDR(WSTR(L'a'), PAD2, WSTR(L'b'), PAD2, WSTR(L'c'), PAD2, WSTR(L'3',L'a')) },
    { D(t3), X_DISCARD, CDR(WSTR(L'a',L'b',L'c',L'd'), WSTR(L'e'), PAD2, WSTR(L'f'), PAD2, WSTR(L'3',L'b')) },
    { D(t3), X(t3, L"a",L"bcd",L"f",L"3c"), CDR(WSTR(L'a'), PAD2, WSTR(L'b',L'c',L'd',L'e'), WSTR(L'f'), PAD2, WSTR(L'3',L'c')) },
    { D(t3), X(t3, L"a",L"b",L"",L"3d"), CDR(WSTR(L'a'), PAD2, WSTR(L'b'), PAD2, WSTR (L'c',L'd',L'e',L'f'), WSTR(L'3',L'd')) },
    // t4 (sequence try-construct = discard)
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ0,CSEQ0,CSEQ0, "4a"), CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','a')) },
    { D(t4), X(t4, CSEQ(ena2,E2a),CSEQ(ena2,E2a),CSEQ0,CSEQ0,CSEQ0, "4b"),
      CDR(DHDR(32,1, 32,(int)E2a), DHDR(32,1, 32,(int)E2a), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','b')) },
    { D(t4), X_DISCARD, // oversize sequence f1
      CDR(DHDR(32,4, 32,0,32,0,32,0,32,0), DHDR(32,1, 32,1), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','c')) },
    { D(t4), X_DISCARD, // out-of-range enum f1
      CDR(DHDR(32,1, 32,4), DHDR(32,1, 32,1), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','d')) },
    { D(t4), X(t4, CSEQ(ena2,E2a),CSEQ(ena2,E1a),CSEQ0,CSEQ0,CSEQ0, "4e"), // f2 -> use_default
      CDR(DHDR(32,1, 32,1), DHDR(32,1, 32,4), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','e')) },
    { D(t4), X_DISCARD, // oversize sequence f2
      CDR(DHDR(32,1, 32,1), DHDR(32,4, 32,0,32,0,32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('4','f')) },
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ(str3,"a"), CSEQ0, CSEQ0, "4g"), // f3 ok
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a')), PAD2, DHDR(32,0), DHDR(32,0), STR('4','g')) },
    { D(t4), X_DISCARD, // f3 oversize
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), DHDR(32,0), STR('4','h')) },
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ0, CSEQ(str3,"a"), CSEQ0, "4i"), // f4 ok
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a')), PAD2, DHDR(32,0), STR('4','i')) },
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ0, CSEQ(str3,"abc"), CSEQ0, "4j"), // f4 -> trim
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), STR('4','j')) },
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ0, CSEQ0, CSEQ(str3,"a"), "4k"), // f5 ok
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a')), PAD2, STR('4','k')) },
    { D(t4), X(t4, CSEQ0,CSEQ0,CSEQ0, CSEQ0, CSEQ(str3,""), "4l"), // f5 -> use_default
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, STR('4','l')) },
    // t5 (sequence try-construct = trim)
    { D(t5), X(t5, CSEQ(ena2, E2a,E1a,E2a), CSEQ0, CSEQ0, CSEQ0, CSEQ0, "5a"), // oversize seq f1
      CDR(DHDR(32,4, 32,1,32,0,32,1,32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('5','a')) },
    { D(t5), X_DISCARD, // out-of-range enum f1 beyond bound
      CDR(DHDR(32,4, 32,1,32,0,32,1,32,4), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('5','b')) },
    { D(t5), X(t5, CSEQ0, CSEQ(ena2, E2a,E1a,E2a), CSEQ0, CSEQ0, CSEQ0, "5c"), // like 5b but f2 (use-default)
      CDR(DHDR(32,0), DHDR(32,4, 32,1,32,0,32,1,32,4), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('5','c')) },
    { D(t5), X(t5, CSEQ0, CSEQ0, CSEQ(str3, "a","b","c"), CSEQ0, CSEQ0, "5d"), // oversize seq f3
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('d')), PAD2, DHDR(32,0), DHDR(32,0), STR('5','d')) },
    { D(t5), X_DISCARD, // f3 w oversize str
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), DHDR(32,0), STR('5','e')) },
    { D(t5), X_DISCARD, // f3 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, DHDR(32,0), DHDR(32,0), STR('5','f')) },
    { D(t5), X(t5, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, "abc"), CSEQ0, "5g"), // f4 w oversize str (use default)
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), STR('5','g')) },
    { D(t5), X(t5, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, "a","b","c"), CSEQ0, "5h"), // f4 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, DHDR(32,0), STR('5','h')) },
    { D(t5), X(t5, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, ""), "5i"), // f5 w oversize str (use default)
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, STR('5','i')) },
    { D(t5), X(t5, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, "a","b","c"), "5j"), // f5 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, STR('5','j')) },
    // t6 (sequence try-construct = use_default)
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ0, "6a"), // oversize seq f1
      CDR(DHDR(32,4, 32,1,32,0,32,1,32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('6','a')) },
    { D(t6), X_DISCARD, // out-of-range enum f1 beyond bound
      CDR(DHDR(32,4, 32,1,32,0,32,1,32,4), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('6','b')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ0, "6c"), // like 5b but f2 (use-default)
      CDR(DHDR(32,0), DHDR(32,4, 32,1,32,0,32,1,32,4), DHDR(32,0), DHDR(32,0), DHDR(32,0), STR('6','c')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ0, "6d"), // oversize seq f3
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('d')), PAD2, DHDR(32,0), DHDR(32,0), STR('6','d')) },
    { D(t6), X_DISCARD, // f3 w oversize str
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), DHDR(32,0), STR('6','e')) },
    { D(t6), X_DISCARD, // f3 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, DHDR(32,0), DHDR(32,0), STR('6','f')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, "abc"), CSEQ0, "6g"), // f4 w oversize str (use default)
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, DHDR(32,0), STR('6','g')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ0, "6h"), // f4 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, DHDR(32,0), STR('6','h')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ(str3, ""), "6i"), // f5 w oversize str (use default)
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,1, STR('a','b','c','d')), PAD3, STR('6','i')) },
    { D(t6), X(t6, CSEQ0, CSEQ0, CSEQ0, CSEQ0, CSEQ0, "6j"), // f5 w oversize str beyond bound
      CDR(DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,0), DHDR(32,4, STR('a'),PAD2,STR('b'),PAD2,STR('c'),PAD2,STR('a','b','c','d')),
          PAD3, STR('6','j')) },
    // t8 (bitmask try-construct)
    { D(t8), X(t8, 1,2,1,2,"8a"), CDR(8,1, 8,2, 8,1, 8,2, STR('8','a')) },
    { D(t8), X_DISCARD, CDR(8,4, 8,2, 8,1, 8,2, STR('8','b')) }, // final bitmask f1 -> discard
    { D(t8), X(t8, 1,0,1,2,"8c"), CDR(8,1, 8,4, 8,1, 8,2, STR('8','c')) }, // final bitmask f2 -> use_default
    { D(t8), X_DISCARD, CDR(8,1, 8,2, 8,4, 8,2, STR('8','d')) }, // appendable bitmask f3 -> discard
    { D(t8), X(t8, 1,2,1,0,"8e"), CDR(8,1, 8,2, 8,1, 8,4, STR('8','e')) }, // appendable bitmask f4 -> use_default
  };

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    struct test const * const test = &tests[i];
    tprintf("running test %"PRIu32" for desc %s\n", i, test->desc->m_typename);

    struct dds_cdrstream_desc desc;
    dds_cdrstream_desc_from_topic_desc (&desc, test->desc);
    assert (desc.ops.ops);

    unsigned char * const xcdr2 = ddsrt_memdup (test->xcdr2, test->xcdr2size);
    uint32_t act_size;
    const enum dds_stream_normalize_result norm_res = dds_stream_normalize (xcdr2, test->xcdr2size, false, XCDR2, &desc, false, &act_size);

    if (test->expected == X_ERROR)
      CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_ERROR);
    else if (test->expected == X_DISCARD)
      CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_DISCARD);
    else
    {
      CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_SUCCESS);

      dds_istream_t is;
      dds_istream_init_well_formed (&is, act_size, xcdr2, XCDR2);

      void * const data = dds_alloc (desc.size);
      dds_stream_read (&is, data, &dds_cdrstream_default_allocator, desc.ops.ops);
      CU_ASSERT_EQ (is.m_index, is.m_size);
      CU_ASSERT_NEQ (test->eq (test->expected, data), 0);
      dds_stream_free_sample (data, &dds_cdrstream_default_allocator, desc.ops.ops);
      dds_free (data);

      dds_istream_init_well_formed (&is, act_size, xcdr2, XCDR2);
      char strbuf[1024];
      dds_stream_print_sample (&is, &desc, strbuf, sizeof (strbuf));
      tprintf ("print: %s\n", strbuf);
    }

    ddsrt_free (xcdr2);
    dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
  }
}

CU_Test (ddsc_cdrstream, normalize_to_istream)
{
  const struct test {
    enum dds_stream_normalize_result expected;
    uint32_t xcdr2size;
    const uint8_t *xcdr2;
  } tests[] = {
    { DDS_STREAM_NORMALIZE_SUCCESS, CDR(32,0, 32,0, 32,0, STR('1','a')) },
    { DDS_STREAM_NORMALIZE_ERROR, CDR(32,2, 32,0, 32,0, STR('1','b')) },
    { DDS_STREAM_NORMALIZE_DISCARD, CDR(32,0, 32,2, 32,0, STR('1','c')) },
  };

  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamTryconstruct_t1_desc);
  assert (desc.ops.ops);

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    struct test const * const test = &tests[i];
    unsigned char * const xcdr2 = ddsrt_memdup (test->xcdr2, test->xcdr2size);
    uint32_t act_size = UINT32_MAX;
    dds_istream_t is = normalize_to_istream_poison_stream ();

    const enum dds_stream_normalize_result norm_res =
      dds_stream_normalize_to_istream (&is, xcdr2, test->xcdr2size, false, XCDR2, &desc, false, &act_size);
    CU_ASSERT_EQ_FATAL (norm_res, test->expected);
    if (test->expected == DDS_STREAM_NORMALIZE_SUCCESS)
    {
      CU_ASSERT_EQ_FATAL (act_size, test->xcdr2size);
      assert_normalize_to_istream_t1_xcdr (&is, xcdr2, test->xcdr2size, &desc);
    }
    else
    {
      CU_ASSERT_EQ_FATAL (act_size, 0);
      assert_normalize_to_istream_empty_stream (&is, XCDR2);
    }
    ddsrt_free (xcdr2);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, normalize_xcdr2_data_to_istream)
{
  const struct test {
    enum dds_stream_normalize_result expected;
    uint32_t xcdr2size;
    const uint8_t *xcdr2;
  } tests[] = {
    { DDS_STREAM_NORMALIZE_SUCCESS, CDR(32,0, 32,0, 32,0, STR('1','a')) },
    { DDS_STREAM_NORMALIZE_ERROR, CDR(32,2, 32,0, 32,0, STR('1','b')) },
    { DDS_STREAM_NORMALIZE_DISCARD, CDR(32,0, 32,2, 32,0, STR('1','c')) },
  };
  const uint32_t fragment_offset = 4;
  const uint32_t suffix_size = 3;

  for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
  {
    struct test const * const test = &tests[i];
    const uint32_t buf_size = fragment_offset + test->xcdr2size + suffix_size;
    unsigned char * const buf = ddsrt_calloc (1, buf_size);
    memcpy (buf + fragment_offset, test->xcdr2, test->xcdr2size);
    uint32_t off = fragment_offset;
    dds_istream_t is = normalize_to_istream_poison_stream ();

    const enum dds_stream_normalize_result norm_res =
      dds_stream_normalize_xcdr2_data_to_istream (&is, (char *) buf, &off, buf_size, false, CdrStreamTryconstruct_t1_desc.m_ops);
    CU_ASSERT_EQ_FATAL (norm_res, test->expected);
    if (test->expected == DDS_STREAM_NORMALIZE_SUCCESS)
    {
      struct dds_cdrstream_desc desc;
      dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamTryconstruct_t1_desc);
      assert (desc.ops.ops);

      CU_ASSERT_EQ_FATAL (off, fragment_offset + test->xcdr2size);
      assert_normalize_to_istream_t1_xcdr (&is, buf + fragment_offset, test->xcdr2size, &desc);
      dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
    }
    else
    {
      CU_ASSERT_EQ_FATAL (off, fragment_offset);
      assert_normalize_to_istream_empty_stream (&is, XCDR2);
    }
    ddsrt_free (buf);
  }
}

static bool eq_seq_seq_unsigned_long (const dds_sequence_sequence_dds_sequence_unsigned_long *a, const dds_sequence_sequence_dds_sequence_unsigned_long *b)
{
  if (a->_length != b->_length)
    return false;
  for (uint32_t i = 0; i < a->_length; i++)
  {
    if (a->_buffer[i]._length != b->_buffer[i]._length)
      return false;
    if (a->_buffer[i]._length > 0 && memcmp (a->_buffer[i]._buffer, b->_buffer[i]._buffer, a->_buffer[i]._length) != 0)
      return false;
  }
  return true;
}

static bool eq_CdrStreamTryconstruct_t7 (const void *va, const void *vb)
{
  const CdrStreamTryconstruct_t7 *a = va;
  const CdrStreamTryconstruct_t7 *b = vb;
  if (!eq_seq_seq_unsigned_long (&a->f1, &b->f1)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f2, &b->f2)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f3, &b->f3)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f4, &b->f4)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f5, &b->f5)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f6, &b->f6)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f7, &b->f7)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f8, &b->f8)) return false;
  if (!eq_seq_seq_unsigned_long (&a->f9, &b->f9)) return false;
  if (strcmp (a->f10, b->f10) != 0) return false;
  return true;
}

static void init_CdrStreamTryconstruct_t7 (struct CdrStreamTryconstruct_t7 *a, unsigned char **cdr, uint32_t *cdrsize, uint32_t fidx, uint32_t n0, uint32_t n1, bool xcdr2)
{
  assert (n0 <= 9 && n1 <= 9);
  memset (a, 0, sizeof (*a));
  dds_sequence_sequence_dds_sequence_unsigned_long *x = NULL;
  switch (fidx) {
    case 0: x = &a->f1; break;
    case 1: x = &a->f2; break;
    case 2: x = &a->f3; break;
    case 3: x = &a->f4; break;
    case 4: x = &a->f5; break;
    case 5: x = &a->f6; break;
    case 6: x = &a->f7; break;
    case 7: x = &a->f8; break;
    case 8: x = &a->f9; break;
    default: abort ();
  }
  assert (x);
  x->_length = x->_maximum = n0;
  x->_release = true;
  x->_buffer = dds_alloc (n0 * sizeof (*x->_buffer));
  for (uint32_t i = 0; i < n0; i++)
  {
    dds_sequence_unsigned_long * const y = &x->_buffer[i];
    y->_length = y->_maximum = n1;
    y->_release = true;
    y->_buffer = dds_alloc (n1 * sizeof (*y->_buffer));
    for (uint32_t j = 0; j < n1; j++)
      y->_buffer[j] = ((j + 1) << 24) | ((j + 1) << 16) | ((j + 1) << 8) | (j + 1);
  }
  a->f10 = dds_alloc (6);
  snprintf (a->f10, 6, "%1"PRIu32"_%1"PRIu32"_%1"PRIu32, fidx, n0, n1);

  if (cdr)
  {
    const uint32_t y_cdrsize = /* prim seq: no dhr */ 0u + /* nelem */ 4u + /* content */ n1 * 4u;
    const uint32_t x_cdrsize = (xcdr2 ? /* dhdr */ 4u : 0u) + /* nelem */ 4u + /* content */ n0 * y_cdrsize;
    *cdrsize = /* 8 * dhr + empty seq */ 8u * (xcdr2 ? 8u : 4u) + x_cdrsize + /* f10 */ 10u;
    *cdr = ddsrt_calloc ((*cdrsize + sizeof (uint32_t) - 1) / sizeof (uint32_t), sizeof (uint32_t));
    uint32_t *d = (uint32_t *) *cdr;
    for (uint32_t i = 0; i < fidx; i++)
    {
      if (xcdr2)
        *d++ = 4; /* dhdr */
      *d++ = 0; /* nelem */
    }
    if (xcdr2)
      *d++ = x_cdrsize - 4 /* dhdr */;
    *d++ = n0;
    for (uint32_t i = 0; i < n0; i++)
    {
      *d++ = n1;
      for (uint32_t j = 0; j < n1; j++)
        *d++ = x->_buffer[i]._buffer[j];
    }
    for (uint32_t i = fidx + 1; i < 9; i++)
    {
      if (xcdr2)
        *d++ = 4; /* dhdr */
      *d++ = 0; /* nelem */
    }
    *d++ = (uint32_t) (strlen (a->f10) + 1);
    memcpy (d, a->f10, strlen (a->f10) + 1);
  }
}

CU_Test (ddsc_cdrstream, tryconstruct_nested_seq)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamTryconstruct_t7_desc);
  assert (desc.ops.ops);
  for (int xcdri = 1; xcdri <= 2; xcdri++)
  {
    const uint32_t xcdrv = (xcdri == 1) ? XCDR1 : XCDR2;
    for (uint32_t fidx = 0; fidx < 9; fidx++)
    {
      const enum { DISCARD, TRIM, DEF } tc0 = fidx / 3, tc1 = fidx % 3;
      for (uint32_t n0 = 1; n0 <= 4; n0++)
      {
        const uint32_t n0cmp = (n0 <= 3) ? n0 : (tc0 == TRIM) ? 3 : 0;
        for (uint32_t n1 = 0; n1 <= 4; n1++)
        {
          const uint32_t n1cmp = (n1 <= 3) ? n1 : (tc1 == TRIM) ? 3 : 0;
          struct CdrStreamTryconstruct_t7 a;
          unsigned char *cdr;
          uint32_t cdrsize;
          init_CdrStreamTryconstruct_t7 (&a, &cdr, &cdrsize, fidx, n0, n1, xcdrv == XCDR2);
          if (n0 <= 3 && n1 <= 3)
          {
            dds_ostream_t os;
            dds_ostream_init (&os, &dds_cdrstream_default_allocator, 0, xcdrv);
            const bool wres = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &a, &desc);
            CU_ASSERT_FATAL (wres);
            CU_ASSERT_MEMEQ_FATAL (os.m_buffer, os.m_index, cdr, cdrsize);
            dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
          }

          uint32_t act_size;
          const enum dds_stream_normalize_result norm_res =
            dds_stream_normalize (cdr, cdrsize, false, xcdrv, &desc, false, &act_size);

          if ((tc0 == DISCARD && n0 > 3) || (tc1 == DISCARD && n1 > 3))
          {
            CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_DISCARD);
          }
          else
          {
            CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_SUCCESS);
            CU_ASSERT_EQ_FATAL (cdrsize, act_size);

            struct CdrStreamTryconstruct_t7 acmp;
            init_CdrStreamTryconstruct_t7 (&acmp, NULL, NULL, fidx, n0cmp, n1cmp, xcdrv == XCDR2);
            snprintf (acmp.f10, strlen (acmp.f10) + 1, "%"PRIu32"_%"PRIu32"_%"PRIu32, fidx, n0, n1);

            struct CdrStreamTryconstruct_t7 ard = {0};
            dds_istream_t is;
            dds_istream_init_well_formed (&is, act_size, cdr, xcdrv);
            dds_stream_read (&is, (char *) &ard, &dds_cdrstream_default_allocator, desc.ops.ops);

            CU_ASSERT_FATAL (eq_CdrStreamTryconstruct_t7 (&ard, &acmp));
            dds_stream_free_sample (&ard, &dds_cdrstream_default_allocator, desc.ops.ops);
            dds_stream_free_sample (&acmp, &dds_cdrstream_default_allocator, desc.ops.ops);
          }

          dds_stream_free_sample (&a, &dds_cdrstream_default_allocator, desc.ops.ops);
          ddsrt_free (cdr);
        }
      }
    }
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}
#undef E2a
#undef E1a
#undef ena2
#undef X_ERROR
#undef X_DISCARD
#undef X
#undef D

static bool eq_CdrStreamSignedUnion_t1 (const CdrStreamSignedUnion_t1 *a, const CdrStreamSignedUnion_t1 *b)
{
  if (a->_d != b->_d)
    return false;
  switch (a->_d)
  {
    case INT8_MIN: return a->_u.f1 == b->_u.f1;
    case -1: return a->_u.f2 == b->_u.f2;
    case 1: return a->_u.f3 == b->_u.f3;
    case INT8_MAX: return a->_u.f4 == b->_u.f4;
  }
  return false;
}

static bool eq_CdrStreamSignedUnion_t2 (const CdrStreamSignedUnion_t2 *a, const CdrStreamSignedUnion_t2 *b)
{
  if (a->_d != b->_d)
    return false;
  switch (a->_d)
  {
    case INT16_MIN: return a->_u.f1 == b->_u.f1;
    case -1: return a->_u.f2 == b->_u.f2;
    case 1: return a->_u.f3 == b->_u.f3;
    case INT16_MAX: return a->_u.f4 == b->_u.f4;
  }
  return false;
}

static bool eq_CdrStreamSignedUnion_t3 (const CdrStreamSignedUnion_t3 *a, const CdrStreamSignedUnion_t3 *b)
{
  if (a->_d != b->_d)
    return false;
  switch (a->_d)
  {
    case INT32_MIN: return a->_u.f1 == b->_u.f1;
    case -1: return a->_u.f2 == b->_u.f2;
    case 1: return a->_u.f3 == b->_u.f3;
    case INT32_MAX: return a->_u.f4 == b->_u.f4;
  }
  return false;
}

static bool eq_CdrStreamSignedUnion_t4 (const CdrStreamSignedUnion_t4 *a, const CdrStreamSignedUnion_t4 *b)
{
  return eq_CdrStreamSignedUnion_t1 (&a->f1, &b->f1)
    && eq_CdrStreamSignedUnion_t2 (&a->f2, &b->f2)
    && eq_CdrStreamSignedUnion_t3 (&a->f3, &b->f3);
}

CU_Test (ddsc_cdrstream, signed_union_discriminators)
{
  static const CdrStreamSignedUnion_t4 tests[] = {
    {
      .f1 = { ._d = INT8_MIN, ._u = { .f1 = 'a' } },
      .f2 = { ._d = INT16_MIN, ._u = { .f1 = 'b' } },
      .f3 = { ._d = INT32_MIN, ._u = { .f1 = 'c' } }
    },
    {
      .f1 = { ._d = -1, ._u = { .f2 = -123 } },
      .f2 = { ._d = -1, ._u = { .f2 = -234 } },
      .f3 = { ._d = -1, ._u = { .f2 = -345 } }
    },
    {
      .f1 = { ._d = 1, ._u = { .f3 = 12345 } },
      .f2 = { ._d = 1, ._u = { .f3 = 23456 } },
      .f3 = { ._d = 1, ._u = { .f3 = 34567 } }
    },
    {
      .f1 = { ._d = INT8_MAX, ._u = { .f4 = 1.25f } },
      .f2 = { ._d = INT16_MAX, ._u = { .f4 = 2.25f } },
      .f3 = { ._d = INT32_MAX, ._u = { .f4 = 3.25f } }
    }
  };

  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamSignedUnion_t4_desc);
  for (uint32_t xcdrv = XCDR1; xcdrv <= XCDR2; xcdrv++)
  {
    for (uint32_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
    {
      dds_ostream_t os = { .m_xcdr_version = xcdrv };
      const bool wres = dds_stream_write_sample (&os, &dds_cdrstream_default_allocator, &tests[i], &desc);
      CU_ASSERT_FATAL (wres);

      void *cdr_copy = ddsrt_memdup (os.m_buffer, os.m_index);
      uint32_t act_size;
      const enum dds_stream_normalize_result nres = dds_stream_normalize (cdr_copy, os.m_index, false, xcdrv, &desc, false, &act_size);
      CU_ASSERT_EQ_FATAL (nres, DDS_STREAM_NORMALIZE_SUCCESS);
      CU_ASSERT_EQ_FATAL (act_size, os.m_index);
      ddsrt_free (cdr_copy);

      CdrStreamSignedUnion_t4 sample_rd;
      memset (&sample_rd, 0, sizeof (sample_rd));
      dds_istream_t is = { .m_buffer = os.m_buffer, .m_index = 0, .m_size = os.m_index, .m_xcdr_version = xcdrv };
      dds_stream_read_sample (&is, &sample_rd, &dds_cdrstream_default_allocator, &desc);
      CU_ASSERT_FATAL (eq_CdrStreamSignedUnion_t4 (&tests[i], &sample_rd));
      dds_ostream_fini (&os, &dds_cdrstream_default_allocator);
    }
  }
  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

// Keep a compact hand-written descriptor for this recursion-limit stress test
// instead of depending on generated test fixtures for:
//
// module CdrStreamRecursive {
//   @final struct t0 {
//     sequence<t0> f1;
//   };
// };
typedef struct dds_sequence_CdrStreamRecursive_t0 {
  uint32_t _maximum;
  uint32_t _length;
  struct CdrStreamRecursive_t0 *_buffer;
  bool _release;
} dds_sequence_CdrStreamRecursive_t0;

typedef struct CdrStreamRecursive_t0 {
  dds_sequence_CdrStreamRecursive_t0 f1;
} CdrStreamRecursive_t0;

static const uint32_t CdrStreamRecursive_t0_ops [] =
{
  /* t0 */
  DDS_OP_ADR | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU, offsetof (CdrStreamRecursive_t0, f1), sizeof (CdrStreamRecursive_t0), (4u << 16u) + 0u /* t0 */,
  DDS_OP_RTS
};

static const uint32_t CdrStreamRecursiveAppendable_t0_ops [] =
{
  /* t0 */
  DDS_OP_DLC,
  DDS_OP_ADR | DDS_OP_TYPE_SEQ | DDS_OP_SUBTYPE_STU, offsetof (CdrStreamRecursive_t0, f1), sizeof (CdrStreamRecursive_t0), (4u << 16u) + 65535u /* t0 */,
  DDS_OP_RTS
};

const dds_topic_descriptor_t CdrStreamRecursive_t0_desc =
{
  .m_size = sizeof (CdrStreamRecursive_t0),
  .m_align = dds_alignof (CdrStreamRecursive_t0),
  .m_flagset = 0u,
  .m_nkeys = 0u,
  .m_typename = "CdrStreamRecursive::t0",
  .m_keys = NULL,
  .m_nops = sizeof (CdrStreamRecursive_t0_ops) / sizeof (CdrStreamRecursive_t0_ops[0]),
  .m_ops = CdrStreamRecursive_t0_ops,
  .m_meta = ""
};

const dds_topic_descriptor_t CdrStreamRecursiveAppendable_t0_desc =
{
  .m_size = sizeof (CdrStreamRecursive_t0),
  .m_align = dds_alignof (CdrStreamRecursive_t0),
  .m_flagset = 0u,
  .m_nkeys = 0u,
  .m_typename = "CdrStreamRecursiveAppendable::t0",
  .m_keys = NULL,
  .m_nops = sizeof (CdrStreamRecursiveAppendable_t0_ops) / sizeof (CdrStreamRecursiveAppendable_t0_ops[0]),
  .m_ops = CdrStreamRecursiveAppendable_t0_ops,
  .m_meta = ""
};

static void init_recursive_appendable_t0_cdr (uint32_t *cdr, uint32_t n)
{
  uint32_t i = 0;
  for (uint32_t level = 0; level < n; level++)
  {
    const uint32_t child_size = (n - level - 1u) * 3u * sizeof (uint32_t);
    const uint32_t seq_size = sizeof (uint32_t) + child_size;
    cdr[i++] = seq_size + sizeof (uint32_t);
    cdr[i++] = seq_size;
    cdr[i++] = (level + 1u < n) ? 1u : 0u;
  }
}

CU_Test (ddsc_cdrstream, recursion_limit_t0)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamRecursive_t0_desc);
  assert (desc.ops.ops);

  const uint32_t n = 128 * 1024;
  const uint32_t cdrsize = n * sizeof (uint32_t);
  uint32_t *cdr = ddsrt_malloc (cdrsize);
  uint32_t i = 0;
  while (i < n - 1)
    cdr[i++] = 1;
  cdr[i++] = 0;

  uint32_t act_size;
  const enum dds_stream_normalize_result norm_res =
    dds_stream_normalize (cdr, cdrsize, false, XCDR1, &desc, false, &act_size);
  CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_ERROR);
  ddsrt_free (cdr);

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}

CU_Test (ddsc_cdrstream, recursion_limit_appendable_t0)
{
  struct dds_cdrstream_desc desc;
  dds_cdrstream_desc_from_topic_desc (&desc, &CdrStreamRecursiveAppendable_t0_desc);
  assert (desc.ops.ops);

  {
    const uint32_t n = 2;
    const uint32_t cdrsize = n * 3u * sizeof (uint32_t);
    uint32_t cdr[2 * 3] = { 0 };
    init_recursive_appendable_t0_cdr (cdr, n);

    uint32_t act_size;
    const enum dds_stream_normalize_result norm_res =
      dds_stream_normalize (cdr, cdrsize, false, XCDR2, &desc, false, &act_size);
    CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_SUCCESS);
    CU_ASSERT_EQ_FATAL (act_size, cdrsize);
  }

  {
    const uint32_t n = 128 * 1024;
    const uint32_t cdrsize = n * 3u * sizeof (uint32_t);
    uint32_t *cdr = ddsrt_malloc (cdrsize);
    init_recursive_appendable_t0_cdr (cdr, n);

    uint32_t act_size;
    const enum dds_stream_normalize_result norm_res =
      dds_stream_normalize (cdr, cdrsize, false, XCDR2, &desc, false, &act_size);
    CU_ASSERT_EQ_FATAL (norm_res, DDS_STREAM_NORMALIZE_ERROR);
    ddsrt_free (cdr);
  }

  dds_cdrstream_desc_fini (&desc, &dds_cdrstream_default_allocator);
}
