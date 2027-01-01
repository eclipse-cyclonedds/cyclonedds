// Copyright(c) 2024 Robert Femmer
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause
#include "CUnit/CUnit.h"
#include "CUnit/Test.h"

#include <stdio.h>
#include <string.h>

#include "dds/security/core/dds_security_serialize.h"
#include "dds/security/core/dds_security_utils.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/string.h"

CU_Test(dds_security_serialize, deserialize_octet_seq)
{
    unsigned char heapdata[] =
    {
        // transformation_kind (OctetArray) 4 bytes
        0x0, 0x0, 0x0, 0x0,
        // master_salt (OctetSeq)
        // length of octet seq
        0x0, 0x0, 0x0, 0x1,
        // the octet sequence
        0x0,
        // This is all the data we attempt to deserialize
        // Three padding bytes that the deserializer will skip
        0x0, 0x0, 0x0,
        // Suppose unknown heap memory starts here. This would be parsed into sender_key_id
        0x0, 0x0, 0x0, 0x0,
        // This would be the length of the next master_send_key.
        0x0, 0x0, 0x0, 0x0,
        // Next would be receiver_specific_key_id.
        0x0, 0x0, 0x0, 0x0,
        // master_receiver_specific_key OctetSeq. This could be any size up to 4GB, which will be allocated.
        // Here, we allocate 16 bytes, which is longer than the 9 bytes we feed to the deserializer.
        0x0, 0x0, 0x0, 0x10,
        // the key
        0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
    };

    // Pass the pointer to the prepared buffer and claim that length is only 9 bytes.
    DDS_Security_Deserializer dser = DDS_Security_Deserializer_new(heapdata, 9);
    DDS_Security_KeyMaterial_AES_GCM_GMAC data;
    int r = DDS_Security_Deserialize_KeyMaterial_AES_GCM_GMAC(dser, &data);
    // This should fail, because 9 bytes is not enough to deserialize the key material
    CU_ASSERT_EQ (r, 0);
    // Specifically, master_receiver_specific_key._buffer should be NULL, because
    // the octet sequence itself is longer than the serialized data according to dser->remain
    CU_ASSERT_EQ (data.master_receiver_specific_key._buffer, NULL);

    ddsrt_free(data.master_salt._buffer);
    ddsrt_free(data.master_sender_key._buffer);
    ddsrt_free(data.master_receiver_specific_key._buffer);
    DDS_Security_Deserializer_free(dser);
}

static int deserialize_pdata (const unsigned char *data, size_t size, DDS_Security_ParticipantBuiltinTopicData **pdata)
{
    // The deserializer aligns pointers rather than offsets, so use an aligned copy. The copy is
    // also exactly as large as the input, which allows address sanitizer to detect overruns.
    unsigned char *buf = ddsrt_memdup(data, size);
    DDS_Security_SecurityException ex = DDS_SECURITY_EXCEPTION_INIT;
    DDS_Security_Deserializer dser = DDS_Security_Deserializer_new(buf, size);
    *pdata = DDS_Security_ParticipantBuiltinTopicData_alloc();
    int r = DDS_Security_Deserialize_ParticipantBuiltinTopicData(dser, *pdata, &ex);
    // An exception must be set if and only if deserialization failed
    CU_ASSERT_EQ (r == 0, ex.message != NULL);
    DDS_Security_Exception_reset(&ex);
    DDS_Security_Deserializer_free(dser);
    ddsrt_free(buf);
    return r;
}

#define PARAM(pid, len) (unsigned char) ((pid) >> 8), (unsigned char) ((pid) & 0xff), 0x0, (len)
#define U32(x) 0x0, 0x0, 0x0, (x)
#define SENTINEL PARAM(0x1, 0)

CU_Test(dds_security_serialize, deserialize_pdata_param_overrun)
{
    // In all cases the lengths inside the first parameter's value cause it to extend beyond the
    // length of the parameter, while remaining within the input and ending at a valid header.
    static const struct {
        const char *name;
        size_t size;
        unsigned char data[64];
    } tests[] = {
        { "guid", 28, {
            PARAM(0x50, 12), U32(1), U32(2), U32(3),
            PARAM(0x7ffe, 0),
            SENTINEL, SENTINEL } },
        { "user_data", 24, {
            PARAM(0x2c, 8), U32(12), 'a', 'b', 'c', 'd',
            PARAM(0x7ffe, 4), 'e', 'f', 'g', 'h',
            SENTINEL } },
        { "identity_token", 28, {
            PARAM(0x1001, 12), U32(2), 'a', 0, 0, 0, U32(0),
            // number of binary properties is missing
            PARAM(0x0, 0),
            SENTINEL, SENTINEL } },
        { "permissions_token", 28, {
            PARAM(0x1002, 12), U32(2), 'a', 0, 0, 0, U32(0),
            PARAM(0x0, 0),
            SENTINEL, SENTINEL } },
        { "property", 36, {
            PARAM(0x59, 16), U32(0), U32(1), U32(2), 'a', 0, 0, 0,
            // length of the binary property is missing
            PARAM(0x0, 4), 0, 0, 0, 0,
            SENTINEL, SENTINEL } },
        { "security_info", 20, {
            PARAM(0x1005, 4), U32(1),
            PARAM(0x7ffe, 0),
            SENTINEL, SENTINEL } }
    };
    for (size_t i = 0; i < sizeof (tests) / sizeof (tests[0]); i++)
    {
        DDS_Security_ParticipantBuiltinTopicData *pdata;
        printf ("%s\n", tests[i].name);
        CU_ASSERT_EQ (deserialize_pdata(tests[i].data, tests[i].size, &pdata), 0);
        DDS_Security_ParticipantBuiltinTopicData_free(pdata);
    }
}

CU_Test(dds_security_serialize, deserialize_pdata_param_trailing)
{
    // Data following the value within a parameter must be skipped, not treated as a parameter
    static const unsigned char data[] = {
        PARAM(0x2c, 16), U32(4), 'a', 'b', 'c', 'd', PARAM(0x1005, 8),
        0x0, 0x0, 0x0, 0x0,
        PARAM(0x1005, 8), U32(1), U32(2),
        SENTINEL
    };
    DDS_Security_ParticipantBuiltinTopicData *pdata;
    CU_ASSERT_NEQ_FATAL (deserialize_pdata(data, sizeof (data), &pdata), 0);
    CU_ASSERT_EQ_FATAL (pdata->user_data.value._length, 4);
    CU_ASSERT_MEMEQ (pdata->user_data.value._buffer, 4, "abcd", 4);
    CU_ASSERT_EQ (pdata->security_info.participant_security_attributes, 1);
    CU_ASSERT_EQ (pdata->security_info.plugin_participant_security_attributes, 2);
    DDS_Security_ParticipantBuiltinTopicData_free(pdata);
}

CU_Test(dds_security_serialize, pdata_roundtrip)
{
    // Vary the length of the octet sequences to cover all possible amounts of padding
    for (uint32_t n = 0; n <= 8; n++)
    {
        DDS_Security_ParticipantBuiltinTopicData *in = DDS_Security_ParticipantBuiltinTopicData_alloc();
        in->key[0] = 1; in->key[1] = 2; in->key[2] = 3;
        in->user_data.value._length = in->user_data.value._maximum = n;
        in->user_data.value._buffer = n ? ddsrt_memdup("12345678", n) : NULL;
        in->identity_token.class_id = ddsrt_strdup("identity");
        in->permissions_token.class_id = ddsrt_strdup("permissions");
        in->permissions_token.binary_properties._length = in->permissions_token.binary_properties._maximum = 1;
        in->permissions_token.binary_properties._buffer = DDS_Security_BinaryPropertySeq_allocbuf(1);
        in->permissions_token.binary_properties._buffer[0].name = ddsrt_strdup("bin");
        in->permissions_token.binary_properties._buffer[0].value._length = n;
        in->permissions_token.binary_properties._buffer[0].value._maximum = n;
        in->permissions_token.binary_properties._buffer[0].value._buffer = n ? ddsrt_memdup("12345678", n) : NULL;
        in->property.value._length = in->property.value._maximum = 1;
        in->property.value._buffer = DDS_Security_PropertySeq_allocbuf(1);
        in->property.value._buffer[0].name = ddsrt_strdup("name");
        in->property.value._buffer[0].value = ddsrt_strdup(&"12345678"[8 - n]);
        in->security_info.participant_security_attributes = 4;
        in->security_info.plugin_participant_security_attributes = 5;

        unsigned char *buf;
        size_t size;
        DDS_Security_Serializer ser = DDS_Security_Serializer_new(16, 16);
        DDS_Security_Serialize_ParticipantBuiltinTopicData(ser, in);
        DDS_Security_Serializer_buffer(ser, &buf, &size);
        DDS_Security_Serializer_free(ser);

        DDS_Security_ParticipantBuiltinTopicData *out;
        CU_ASSERT_NEQ_FATAL (deserialize_pdata(buf, size, &out), 0);
        CU_ASSERT_MEMEQ (out->key, sizeof (out->key), in->key, sizeof (in->key));
        CU_ASSERT_EQ_FATAL (out->user_data.value._length, n);
        if (n > 0)
            CU_ASSERT_MEMEQ (out->user_data.value._buffer, n, in->user_data.value._buffer, n);
        CU_ASSERT_STREQ (out->identity_token.class_id, "identity");
        CU_ASSERT_STREQ (out->permissions_token.class_id, "permissions");
        CU_ASSERT_EQ_FATAL (out->permissions_token.binary_properties._length, 1);
        CU_ASSERT_EQ (out->permissions_token.binary_properties._buffer[0].value._length, n);
        CU_ASSERT_EQ_FATAL (out->property.value._length, 1);
        CU_ASSERT_STREQ (out->property.value._buffer[0].value, in->property.value._buffer[0].value);
        CU_ASSERT_EQ (out->property.binary_value._length, 0);
        CU_ASSERT_EQ (out->security_info.participant_security_attributes, 4);
        CU_ASSERT_EQ (out->security_info.plugin_participant_security_attributes, 5);

        DDS_Security_ParticipantBuiltinTopicData_free(out);
        DDS_Security_ParticipantBuiltinTopicData_free(in);
        ddsrt_free(buf);
    }
}
