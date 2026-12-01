// Copyright(c) 2006 to 2020 ZettaScale Technology and others
//
// This program and the accompanying materials are made available under the
// terms of the Eclipse Public License v. 2.0 which is available at
// http://www.eclipse.org/legal/epl-2.0, or the Eclipse Distribution License
// v. 1.0 which is available at
// http://www.eclipse.org/org/documents/edl-v10.php.
//
// SPDX-License-Identifier: EPL-2.0 OR BSD-3-Clause

#include "CUnit/Test.h"
#include "dds/dds.h"
#include "dds/ddsrt/environ.h"
#include "dds/ddsi/ddsi_endpoint.h"
#include "dds/ddsi/ddsi_entity_index.h"
#include "dds/ddsi/ddsi_plist.h"
#include "dds/ddsi/ddsi_serdata.h"
#include "dds__entity.h"
#include "dds__serdata_default.h"
#include "ddsi__participant.h"
#include "ddsi__plist.h"
#include "ddsi__whc.h"
#include "test_common.h"
#include <assert.h>
#include <string.h>

/****************************************************************************
 * Convenience global policies
 ****************************************************************************/
struct pol_userdata {
    void *value;
    size_t sz;
};

struct pol_topicdata {
    void *value;
    size_t sz;
};

struct pol_groupdata {
    void *value;
    size_t sz;
};

struct pol_durability {
    dds_durability_kind_t kind;
};

struct pol_history {
    dds_history_kind_t kind;
    int32_t depth;
};

struct pol_resource_limits {
    int32_t max_samples;
    int32_t max_instances;
    int32_t max_samples_per_instance;
};

struct pol_presentation {
    dds_presentation_access_scope_kind_t access_scope;
    bool coherent_access;
    bool ordered_access;
};

struct pol_lifespan {
    dds_duration_t lifespan;
};

struct pol_deadline {
    dds_duration_t deadline;
};

struct pol_latency_budget {
    dds_duration_t duration;
};

struct pol_ownership {
    dds_ownership_kind_t kind;
};

struct pol_ownership_strength {
    int32_t value;
};

struct pol_liveliness {
    dds_liveliness_kind_t kind;
    dds_duration_t lease_duration;
};

struct pol_time_based_filter {
    dds_duration_t minimum_separation;
};

struct pol_partition {
    uint32_t n;
    char **ps;
};

struct pol_reliability {
    dds_reliability_kind_t kind;
    dds_duration_t max_blocking_time;
};

struct pol_transport_priority {
    int32_t value;
};

struct pol_destination_order {
    dds_destination_order_kind_t kind;
};

struct pol_writer_data_lifecycle {
    bool autodispose;
};

struct pol_reader_data_lifecycle {
    dds_duration_t autopurge_nowriter_samples_delay;
    dds_duration_t autopurge_disposed_samples_delay;
};

struct pol_durability_service {
    dds_duration_t service_cleanup_delay;
    dds_history_kind_t history_kind;
    int32_t history_depth;
    int32_t max_samples;
    int32_t max_instances;
    int32_t max_samples_per_instance;
};

struct pol_type_consistency_enforcement {
  dds_type_consistency_kind_t kind;
  bool ignore_sequence_bounds;
  bool ignore_string_bounds;
  bool ignore_member_names;
  bool prevent_type_widening;
  bool force_type_validation;
};

static struct pol_userdata g_pol_userdata;
static struct pol_topicdata g_pol_topicdata;
static struct pol_groupdata g_pol_groupdata;
static struct pol_durability g_pol_durability;
static struct pol_history g_pol_history;
static struct pol_resource_limits g_pol_resource_limits;
static struct pol_presentation g_pol_presentation;
static struct pol_lifespan g_pol_lifespan;
static struct pol_deadline g_pol_deadline;
static struct pol_latency_budget g_pol_latency_budget;
static struct pol_ownership g_pol_ownership;
static struct pol_ownership_strength g_pol_ownership_strength;
static struct pol_liveliness g_pol_liveliness;
static struct pol_time_based_filter g_pol_time_based_filter;
static struct pol_partition g_pol_partition;
static struct pol_reliability g_pol_reliability;
static struct pol_transport_priority g_pol_transport_priority;
static struct pol_destination_order g_pol_destination_order;
static struct pol_writer_data_lifecycle g_pol_writer_data_lifecycle;
static struct pol_reader_data_lifecycle g_pol_reader_data_lifecycle;
static struct pol_durability_service g_pol_durability_service;
static struct pol_type_consistency_enforcement g_pol_type_consistency_enforcement;


static const char* c_userdata  = "user_key";
static const char* c_topicdata = "topic_key";
static const char* c_groupdata = "group_key";
static const char* c_partitions[] = {"Partition1", "Partition2"};
static const char* c_property_names[] = {"prop1", "prop2", "prop3"};
static const char* c_property_values[] = {"val1", "val2", "val3"};
static const char* c_bproperty_names[] = {"bprop1", "bprop2", "bprop3"};
static const unsigned char c_bproperty_values[3][3] = {{0x0, 0x1, 0x2}, {0x2, 0x3, 0x4}, {0x5, 0x6, 0x7}};


/****************************************************************************
 * Test initializations and teardowns.
 ****************************************************************************/
static dds_qos_t *g_qos = NULL;

static void
qos_init(void)
{
    g_qos = dds_create_qos();
    CU_ASSERT_NEQ_FATAL (g_qos, NULL);

    g_pol_userdata.value = (void*)c_userdata;
    g_pol_userdata.sz = strlen((char*)g_pol_userdata.value) + 1;

    g_pol_topicdata.value = (void*)c_topicdata;
    g_pol_topicdata.sz = strlen((char*)g_pol_topicdata.value) + 1;

    g_pol_groupdata.value = (void*)c_groupdata;
    g_pol_groupdata.sz = strlen((char*)g_pol_groupdata.value) + 1;

    g_pol_durability.kind = DDS_DURABILITY_TRANSIENT;

    g_pol_history.kind  = DDS_HISTORY_KEEP_LAST;
    g_pol_history.depth = 1;

    g_pol_resource_limits.max_samples = 1;
    g_pol_resource_limits.max_instances = 1;
    g_pol_resource_limits.max_samples_per_instance = 1;

    g_pol_presentation.access_scope = DDS_PRESENTATION_INSTANCE;
    g_pol_presentation.coherent_access = true;
    g_pol_presentation.ordered_access = true;

    g_pol_lifespan.lifespan = 10000;

    g_pol_deadline.deadline = 20000;

    g_pol_latency_budget.duration = 30000;

    g_pol_ownership.kind = DDS_OWNERSHIP_EXCLUSIVE;

    g_pol_ownership_strength.value = 10;

    g_pol_liveliness.kind = DDS_LIVELINESS_AUTOMATIC;
    g_pol_liveliness.lease_duration = 40000;

    g_pol_time_based_filter.minimum_separation = 50000;

    g_pol_partition.ps = (char**)c_partitions;
    g_pol_partition.n  = 2;

    g_pol_reliability.kind = DDS_RELIABILITY_RELIABLE;
    g_pol_reliability.max_blocking_time = 60000;

    g_pol_transport_priority.value = 42;

    g_pol_destination_order.kind = DDS_DESTINATIONORDER_BY_SOURCE_TIMESTAMP;

    g_pol_writer_data_lifecycle.autodispose = true;

    g_pol_reader_data_lifecycle.autopurge_disposed_samples_delay = 70000;
    g_pol_reader_data_lifecycle.autopurge_nowriter_samples_delay = 80000;

    g_pol_durability_service.history_depth = 1;
    g_pol_durability_service.history_kind = DDS_HISTORY_KEEP_LAST;
    g_pol_durability_service.max_samples = 2;
    g_pol_durability_service.max_instances = 3;
    g_pol_durability_service.max_samples_per_instance = 4;
    g_pol_durability_service.service_cleanup_delay = 90000;

    g_pol_type_consistency_enforcement.kind = DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION;
    g_pol_type_consistency_enforcement.ignore_sequence_bounds = true;
    g_pol_type_consistency_enforcement.ignore_string_bounds = false;
    g_pol_type_consistency_enforcement.ignore_member_names = true;
    g_pol_type_consistency_enforcement.prevent_type_widening = false;
    g_pol_type_consistency_enforcement.force_type_validation = true;
}

static void
qos_fini(void)
{
    dds_delete_qos(g_qos);
}

static void
set_copy_source_qos(dds_qos_t *qos)
{
    dds_qset_partition(qos, g_pol_partition.n, (const char **)g_pol_partition.ps);
    dds_qset_userdata(qos, g_pol_userdata.value, g_pol_userdata.sz);
    dds_qset_prop(qos, c_property_names[0], c_property_values[0]);
    dds_qset_bprop(qos, c_bproperty_names[0], c_bproperty_values[0], sizeof (c_bproperty_values[0]));
    dds_qset_data_representation(qos, 2, (dds_data_representation_id_t []) { DDS_DATA_REPRESENTATION_XCDR2, DDS_DATA_REPRESENTATION_XCDR1 });
}

static void
assert_copy_source_qos(const dds_qos_t *qos)
{
    struct pol_partition partition = { 0, NULL };
    struct pol_userdata userdata = { NULL, 0 };
    char *value = NULL;
    void *bvalue = NULL;
    size_t size = 0;
    uint32_t nids = 0;
    dds_data_representation_id_t *ids = NULL;

    CU_ASSERT_FATAL (dds_qget_partition(qos, &partition.n, &partition.ps));
    CU_ASSERT_EQ_FATAL (partition.n, g_pol_partition.n);
    for (uint32_t cnt = 0; cnt < partition.n; cnt++) {
        CU_ASSERT_STREQ_FATAL (partition.ps[cnt], g_pol_partition.ps[cnt]);
        dds_free (partition.ps[cnt]);
    }
    dds_free (partition.ps);

    CU_ASSERT_FATAL (dds_qget_userdata(qos, &userdata.value, &userdata.sz));
    CU_ASSERT_EQ_FATAL (userdata.sz, g_pol_userdata.sz);
    CU_ASSERT_STREQ_FATAL (userdata.value, g_pol_userdata.value);
    dds_free (userdata.value);

    CU_ASSERT_FATAL (dds_qget_prop(qos, c_property_names[0], &value));
    CU_ASSERT_STREQ_FATAL (value, c_property_values[0]);
    dds_free (value);

    CU_ASSERT_FATAL (dds_qget_bprop(qos, c_bproperty_names[0], &bvalue, &size));
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[0], sizeof (c_bproperty_values[0]));
    dds_free (bvalue);

    CU_ASSERT_FATAL (dds_qget_data_representation(qos, &nids, &ids));
    CU_ASSERT_EQ_FATAL (nids, 2);
    CU_ASSERT_EQ_FATAL (ids[0], DDS_DATA_REPRESENTATION_XCDR2);
    CU_ASSERT_EQ_FATAL (ids[1], DDS_DATA_REPRESENTATION_XCDR1);
    dds_free (ids);
}

/****************************************************************************
 * API tests
 ****************************************************************************/
CU_Test(ddsc_qos, copy_bad_source, .init=qos_init, .fini=qos_fini)
{
    dds_return_t result;

        result = dds_copy_qos(g_qos, NULL);
        CU_ASSERT_EQ_FATAL (result, DDS_RETCODE_BAD_PARAMETER);
}

CU_Test(ddsc_qos, copy_bad_destination, .init=qos_init, .fini=qos_fini)
{
        dds_return_t result;

        result = dds_copy_qos(NULL, g_qos);
        CU_ASSERT_EQ_FATAL (result, DDS_RETCODE_BAD_PARAMETER);
}

CU_Test(ddsc_qos, copy_with_partition, .init=qos_init, .fini=qos_fini)
{
        dds_return_t result;
        dds_qos_t *qos;
        struct pol_partition p = { 0, NULL };

        qos = dds_create_qos();
        CU_ASSERT_NEQ_FATAL (qos, NULL);

        dds_qset_partition(g_qos, g_pol_partition.n, (const char **)g_pol_partition.ps);
        result = dds_copy_qos(qos, g_qos);

        CU_ASSERT_EQ_FATAL (result, DDS_RETCODE_OK);
        dds_qget_partition(qos, &p.n, &p.ps);
        CU_ASSERT_EQ_FATAL (p.n, g_pol_partition.n);

        for (uint32_t cnt = 0; cnt < p.n; cnt++) {
            CU_ASSERT_STREQ_FATAL (p.ps[cnt], g_pol_partition.ps[cnt]);
        }

        for (uint32_t cnt = 0; cnt < p.n; cnt++) {
            dds_free (p.ps[cnt]);
        }
        dds_free (p.ps);
        dds_delete_qos(qos);
}

CU_Test(ddsc_qos, copy_overwrites_existing, .init=qos_init, .fini=qos_fini)
{
        static const char *old_partitions[] = { "OldPartition1", "OldPartition2" };
        static const unsigned char old_bproperty_value[] = { 0xa0, 0xb1, 0xc2, 0xd3 };
        dds_return_t result;
        dds_qos_t *qos;
        char *value = NULL;
        void *bvalue = NULL;
        size_t size = 0;

        qos = dds_create_qos();
        CU_ASSERT_NEQ_FATAL (qos, NULL);

        set_copy_source_qos(g_qos);

        dds_qset_partition(qos, 2, old_partitions);
        dds_qset_userdata(qos, "old-user-data", strlen("old-user-data") + 1);
        dds_qset_prop(qos, "old_prop", "old_value");
        dds_qset_bprop(qos, "old_bprop", old_bproperty_value, sizeof (old_bproperty_value));
        dds_qset_data_representation(qos, 1, (dds_data_representation_id_t []) { DDS_DATA_REPRESENTATION_XCDR1 });

        result = dds_copy_qos(qos, g_qos);
        CU_ASSERT_EQ_FATAL (result, DDS_RETCODE_OK);
        assert_copy_source_qos(qos);
        CU_ASSERT_FATAL (!dds_qget_prop(qos, "old_prop", &value));
        CU_ASSERT_FATAL (!dds_qget_bprop(qos, "old_bprop", &bvalue, &size));

        dds_delete_qos(qos);
}

CU_Test(ddsc_qos, copy_self, .init=qos_init, .fini=qos_fini)
{
        dds_return_t result;

        set_copy_source_qos(g_qos);
        result = dds_copy_qos(g_qos, g_qos);

        CU_ASSERT_EQ_FATAL (result, DDS_RETCODE_OK);
        assert_copy_source_qos(g_qos);
}

CU_Test(ddsc_qos, userdata, .init=qos_init, .fini=qos_fini)
{
    struct pol_userdata p = { NULL, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_userdata(NULL, g_pol_userdata.value, g_pol_userdata.sz);
    dds_qget_userdata(NULL, &p.value, &p.sz);
    dds_qget_userdata(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_userdata(g_qos, g_pol_userdata.value, g_pol_userdata.sz);
    dds_qget_userdata(g_qos, &p.value, &p.sz);
    CU_ASSERT_EQ_FATAL (p.sz, g_pol_userdata.sz);
    CU_ASSERT_STREQ_FATAL (p.value, g_pol_userdata.value);

    dds_free(p.value);
}

CU_Test(ddsc_qos, topicdata, .init=qos_init, .fini=qos_fini)
{
    struct pol_topicdata p = { NULL, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_topicdata(NULL, g_pol_topicdata.value, g_pol_topicdata.sz);
    dds_qget_topicdata(NULL, &p.value, &p.sz);
    dds_qget_topicdata(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_topicdata(g_qos, g_pol_topicdata.value, g_pol_topicdata.sz);
    dds_qget_topicdata(g_qos, &p.value, &p.sz);
    CU_ASSERT_EQ_FATAL (p.sz, g_pol_topicdata.sz);
    CU_ASSERT_STREQ_FATAL (p.value, g_pol_topicdata.value);

    dds_free(p.value);
}

CU_Test(ddsc_qos, groupdata, .init=qos_init, .fini=qos_fini)
{
    struct pol_groupdata p = { NULL, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_groupdata(NULL, g_pol_groupdata.value, g_pol_groupdata.sz);
    dds_qget_groupdata(NULL, &p.value, &p.sz);
    dds_qget_groupdata(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_groupdata(g_qos, g_pol_groupdata.value, g_pol_groupdata.sz);
    dds_qget_groupdata(g_qos, &p.value, &p.sz);
    CU_ASSERT_EQ_FATAL (p.sz, g_pol_groupdata.sz);
    CU_ASSERT_STREQ_FATAL (p.value, g_pol_groupdata.value);

    dds_free(p.value);
}

CU_Test(ddsc_qos, durability, .init=qos_init, .fini=qos_fini)
{
    struct pol_durability p = { DDS_DURABILITY_VOLATILE };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_durability(NULL, g_pol_durability.kind);
    dds_qget_durability(NULL, &p.kind);
    dds_qget_durability(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_durability(g_qos, g_pol_durability.kind);
    dds_qget_durability(g_qos, &p.kind);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_durability.kind);
}

CU_Test(ddsc_qos, history, .init=qos_init, .fini=qos_fini)
{
    struct pol_history p = { DDS_HISTORY_KEEP_ALL, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_history(NULL, g_pol_history.kind, g_pol_history.depth);
    dds_qget_history(NULL, &p.kind, &p.depth);
    dds_qget_history(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_history(g_qos, g_pol_history.kind, g_pol_history.depth);
    dds_qget_history(g_qos, &p.kind, &p.depth);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_history.kind);
    CU_ASSERT_EQ_FATAL (p.depth, g_pol_history.depth);
}

CU_Test(ddsc_qos, resource_limits, .init=qos_init, .fini=qos_fini)
{
    struct pol_resource_limits p = { 0, 0, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_resource_limits(NULL, g_pol_resource_limits.max_samples, g_pol_resource_limits.max_instances, g_pol_resource_limits.max_samples_per_instance);
    dds_qget_resource_limits(NULL, &p.max_samples, &p.max_instances, &p.max_samples_per_instance);
    dds_qget_resource_limits(g_qos, NULL, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_resource_limits(g_qos, g_pol_resource_limits.max_samples, g_pol_resource_limits.max_instances, g_pol_resource_limits.max_samples_per_instance);
    dds_qget_resource_limits(g_qos, &p.max_samples, &p.max_instances, &p.max_samples_per_instance);
    CU_ASSERT_EQ_FATAL (p.max_samples, g_pol_resource_limits.max_samples);
    CU_ASSERT_EQ_FATAL (p.max_instances, g_pol_resource_limits.max_instances);
    CU_ASSERT_EQ_FATAL (p.max_samples_per_instance, g_pol_resource_limits.max_samples_per_instance);
}

CU_Test(ddsc_qos, presentation, .init=qos_init, .fini=qos_fini)
{
    struct pol_presentation p = { DDS_PRESENTATION_INSTANCE, false, false };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_presentation(NULL, g_pol_presentation.access_scope, g_pol_presentation.coherent_access, g_pol_presentation.ordered_access);
    dds_qget_presentation(NULL, &p.access_scope, &p.coherent_access, &p.ordered_access);
    dds_qget_presentation(g_qos, NULL, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_presentation(g_qos, g_pol_presentation.access_scope, g_pol_presentation.coherent_access, g_pol_presentation.ordered_access);
    dds_qget_presentation(g_qos, &p.access_scope, &p.coherent_access, &p.ordered_access);
    CU_ASSERT_EQ_FATAL (p.access_scope, g_pol_presentation.access_scope);
    CU_ASSERT_EQ_FATAL (p.coherent_access, g_pol_presentation.coherent_access);
    CU_ASSERT_EQ_FATAL (p.ordered_access, g_pol_presentation.ordered_access);
}

CU_Test(ddsc_qos, lifespan, .init=qos_init, .fini=qos_fini)
{
    struct pol_lifespan p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_lifespan(NULL, g_pol_lifespan.lifespan);
    dds_qget_lifespan(NULL, &p.lifespan);
    dds_qget_lifespan(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_lifespan(g_qos, g_pol_lifespan.lifespan);
    dds_qget_lifespan(g_qos, &p.lifespan);
    CU_ASSERT_EQ_FATAL (p.lifespan, g_pol_lifespan.lifespan);
}

CU_Test(ddsc_qos, deadline, .init=qos_init, .fini=qos_fini)
{
    struct pol_deadline p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_deadline(NULL, g_pol_deadline.deadline);
    dds_qget_deadline(NULL, &p.deadline);
    dds_qget_deadline(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_deadline(g_qos, g_pol_deadline.deadline);
    dds_qget_deadline(g_qos, &p.deadline);
    CU_ASSERT_EQ_FATAL (p.deadline, g_pol_deadline.deadline);
}

CU_Test(ddsc_qos, latency_budget, .init=qos_init, .fini=qos_fini)
{
    struct pol_latency_budget p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_latency_budget(NULL, g_pol_latency_budget.duration);
    dds_qget_latency_budget(NULL, &p.duration);
    dds_qget_latency_budget(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_latency_budget(g_qos, g_pol_latency_budget.duration);
    dds_qget_latency_budget(g_qos, &p.duration);
    CU_ASSERT_EQ_FATAL (p.duration, g_pol_latency_budget.duration);
}

CU_Test(ddsc_qos, ownership, .init=qos_init, .fini=qos_fini)
{
    struct pol_ownership p = { DDS_OWNERSHIP_SHARED };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_ownership(NULL, g_pol_ownership.kind);
    dds_qget_ownership(NULL, &p.kind);
    dds_qget_ownership(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_ownership(g_qos, g_pol_ownership.kind);
    dds_qget_ownership(g_qos, &p.kind);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_ownership.kind);
}

CU_Test(ddsc_qos, ownership_strength, .init=qos_init, .fini=qos_fini)
{
    struct pol_ownership_strength p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_ownership_strength(NULL, g_pol_ownership_strength.value);
    dds_qget_ownership_strength(NULL, &p.value);
    dds_qget_ownership_strength(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_ownership_strength(g_qos, g_pol_ownership_strength.value);
    dds_qget_ownership_strength(g_qos, &p.value);
    CU_ASSERT_EQ_FATAL (p.value, g_pol_ownership_strength.value);
}

CU_Test(ddsc_qos, liveliness, .init=qos_init, .fini=qos_fini)
{
    struct pol_liveliness p = { DDS_LIVELINESS_AUTOMATIC, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_liveliness(NULL, g_pol_liveliness.kind, g_pol_liveliness.lease_duration);
    dds_qget_liveliness(NULL, &p.kind, &p.lease_duration);
    dds_qget_liveliness(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_liveliness(g_qos, g_pol_liveliness.kind, g_pol_liveliness.lease_duration);
    dds_qget_liveliness(g_qos, &p.kind, &p.lease_duration);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_liveliness.kind);
    CU_ASSERT_EQ_FATAL (p.lease_duration, g_pol_liveliness.lease_duration);
}

CU_Test(ddsc_qos, time_base_filter, .init=qos_init, .fini=qos_fini)
{
    struct pol_time_based_filter p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_time_based_filter(NULL, g_pol_time_based_filter.minimum_separation);
    dds_qget_time_based_filter(NULL, &p.minimum_separation);
    dds_qget_time_based_filter(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_time_based_filter(g_qos, g_pol_time_based_filter.minimum_separation);
    dds_qget_time_based_filter(g_qos, &p.minimum_separation);
    CU_ASSERT_EQ_FATAL (p.minimum_separation, g_pol_time_based_filter.minimum_separation);
}

CU_Test(ddsc_qos, partition, .init=qos_init, .fini=qos_fini)
{
    struct pol_partition p = { 0, NULL };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_partition(NULL, g_pol_partition.n, c_partitions);
    dds_qget_partition(NULL, &p.n, &p.ps);
    dds_qget_partition(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_partition(g_qos, g_pol_partition.n, c_partitions);
    dds_qget_partition(g_qos, &p.n, &p.ps);
    CU_ASSERT_EQ_FATAL (p.n, 2);
    CU_ASSERT_EQ_FATAL (p.n, g_pol_partition.n);
    CU_ASSERT_STREQ_FATAL (p.ps[0], g_pol_partition.ps[0]);
    CU_ASSERT_STREQ_FATAL (p.ps[1], g_pol_partition.ps[1]);

    dds_free(p.ps[0]);
    dds_free(p.ps[1]);
    dds_free(p.ps);
}

CU_Test(ddsc_qos, reliability, .init=qos_init, .fini=qos_fini)
{
    struct pol_reliability p = { DDS_RELIABILITY_BEST_EFFORT, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_reliability(NULL, g_pol_reliability.kind, g_pol_reliability.max_blocking_time);
    dds_qget_reliability(NULL, &p.kind, &p.max_blocking_time);
    dds_qget_reliability(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_reliability(g_qos, g_pol_reliability.kind, g_pol_reliability.max_blocking_time);
    dds_qget_reliability(g_qos, &p.kind, &p.max_blocking_time);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_reliability.kind);
    CU_ASSERT_EQ_FATAL (p.max_blocking_time, g_pol_reliability.max_blocking_time);
}

CU_Test(ddsc_qos, transport_priority, .init=qos_init, .fini=qos_fini)
{
    struct pol_transport_priority p = { 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_transport_priority(NULL, g_pol_transport_priority.value);
    dds_qget_transport_priority(NULL, &p.value);
    dds_qget_transport_priority(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_transport_priority(g_qos, g_pol_transport_priority.value);
    dds_qget_transport_priority(g_qos, &p.value);
    CU_ASSERT_EQ_FATAL (p.value, g_pol_transport_priority.value);
}

CU_Test(ddsc_qos, destination_order, .init=qos_init, .fini=qos_fini)
{
    struct pol_destination_order p = { DDS_DESTINATIONORDER_BY_RECEPTION_TIMESTAMP };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_destination_order(NULL, g_pol_destination_order.kind);
    dds_qget_destination_order(NULL, &p.kind);
    dds_qget_destination_order(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_destination_order(g_qos, g_pol_destination_order.kind);
    dds_qget_destination_order(g_qos, &p.kind);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_destination_order.kind);
}

CU_Test(ddsc_qos, writer_data_lifecycle, .init=qos_init, .fini=qos_fini)
{
    struct pol_writer_data_lifecycle p = { false };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_writer_data_lifecycle(NULL, g_pol_writer_data_lifecycle.autodispose);
    dds_qget_writer_data_lifecycle(NULL, &p.autodispose);
    dds_qget_writer_data_lifecycle(g_qos, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_writer_data_lifecycle(g_qos, g_pol_writer_data_lifecycle.autodispose);
    dds_qget_writer_data_lifecycle(g_qos, &p.autodispose);
    CU_ASSERT_EQ_FATAL (p.autodispose, g_pol_writer_data_lifecycle.autodispose);
}

CU_Test(ddsc_qos, reader_data_lifecycle, .init=qos_init, .fini=qos_fini)
{
    struct pol_reader_data_lifecycle p = { 0, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_reader_data_lifecycle(NULL, g_pol_reader_data_lifecycle.autopurge_nowriter_samples_delay, g_pol_reader_data_lifecycle.autopurge_disposed_samples_delay);
    dds_qget_reader_data_lifecycle(NULL, &p.autopurge_nowriter_samples_delay, &p.autopurge_disposed_samples_delay);
    dds_qget_reader_data_lifecycle(g_qos, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_reader_data_lifecycle(g_qos, g_pol_reader_data_lifecycle.autopurge_nowriter_samples_delay, g_pol_reader_data_lifecycle.autopurge_disposed_samples_delay);
    dds_qget_reader_data_lifecycle(g_qos, &p.autopurge_nowriter_samples_delay, &p.autopurge_disposed_samples_delay);
    CU_ASSERT_EQ_FATAL (p.autopurge_nowriter_samples_delay, g_pol_reader_data_lifecycle.autopurge_nowriter_samples_delay);
    CU_ASSERT_EQ_FATAL (p.autopurge_disposed_samples_delay, g_pol_reader_data_lifecycle.autopurge_disposed_samples_delay);
}

CU_Test(ddsc_qos, durability_service, .init=qos_init, .fini=qos_fini)
{
    struct pol_durability_service p = { 0, DDS_HISTORY_KEEP_LAST, 0, 0, 0, 0 };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_durability_service(NULL,
            g_pol_durability_service.service_cleanup_delay,
            g_pol_durability_service.history_kind,
            g_pol_durability_service.history_depth,
            g_pol_durability_service.max_samples,
            g_pol_durability_service.max_instances,
            g_pol_durability_service.max_samples_per_instance);
    dds_qget_durability_service(NULL,
            &p.service_cleanup_delay,
            &p.history_kind,
            &p.history_depth,
            &p.max_samples,
            &p.max_instances,
            &p.max_samples_per_instance);
    dds_qget_durability_service(g_qos,
            NULL,
            NULL,
            NULL,
            NULL,
            NULL,
            NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_durability_service(g_qos,
            g_pol_durability_service.service_cleanup_delay,
            g_pol_durability_service.history_kind,
            g_pol_durability_service.history_depth,
            g_pol_durability_service.max_samples,
            g_pol_durability_service.max_instances,
            g_pol_durability_service.max_samples_per_instance);
    dds_qget_durability_service(g_qos,
            &p.service_cleanup_delay,
            &p.history_kind,
            &p.history_depth,
            &p.max_samples,
            &p.max_instances,
            &p.max_samples_per_instance);
    CU_ASSERT_EQ_FATAL (p.service_cleanup_delay, g_pol_durability_service.service_cleanup_delay);
    CU_ASSERT_EQ_FATAL (p.history_kind, g_pol_durability_service.history_kind);
    CU_ASSERT_EQ_FATAL (p.history_depth, g_pol_durability_service.history_depth);
    CU_ASSERT_EQ_FATAL (p.max_samples, g_pol_durability_service.max_samples);
    CU_ASSERT_EQ_FATAL (p.max_instances, g_pol_durability_service.max_instances);
    CU_ASSERT_EQ_FATAL (p.max_samples_per_instance, g_pol_durability_service.max_samples_per_instance);
}

CU_Test(ddsc_qos, property, .init=qos_init, .fini=qos_fini)
{
    char * value = NULL;
    char ** names = NULL;
    uint32_t cnt = 0;

    /* NULLs shouldn't crash and be a noops. */
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, NULL, NULL));
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, c_property_names[0], NULL));
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, NULL, &value));
    CU_ASSERT_FATAL (!dds_qget_prop (NULL, c_property_names[0], &value));

    dds_qset_prop (g_qos, NULL, NULL);
    dds_qset_prop (g_qos, NULL, c_property_values[0]);
    dds_qset_prop (NULL, c_property_names[0], c_property_values[0]);

    /* Set null value should not succeed, setting empty string should */
    dds_qset_prop (g_qos, c_property_names[0], NULL);
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, c_property_names[0], &value));
    dds_qset_prop (g_qos, c_property_names[0], "");
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, "");
    dds_free (value);

    /* Getting after setting, should yield the original input. */
    dds_qset_prop (g_qos, c_property_names[0], c_property_values[0]);
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[0]);
    dds_free (value);

    /* Overwrite value for existing property (and reset value) */
    dds_qset_prop (g_qos, c_property_names[0], c_property_values[1]);
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[1]);
    dds_free (value);
    dds_qset_prop (g_qos, c_property_names[0], c_property_values[0]);

    /* Set 2nd prop and get length */
    dds_qset_prop (g_qos, c_property_names[1], c_property_values[1]);
    CU_ASSERT_NEQ_FATAL (dds_qget_propnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 2);

    /* Set another property and get list of property names */
    dds_qset_prop (g_qos, c_property_names[2], c_property_values[2]);
    CU_ASSERT_NEQ_FATAL (dds_qget_propnames (g_qos, &cnt, &names), 0);
    CU_ASSERT_EQ_FATAL (cnt, 3);
    for (uint32_t i = 0; i < cnt; i++)
    {
        CU_ASSERT_STREQ_FATAL (names[i], c_property_names[i]);
        dds_free (names[i]);
    }
    dds_free (names);

    /* Unset a property and check if removed */
    dds_qunset_prop (g_qos, c_property_names[1]);
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, c_property_names[1], &value));
    CU_ASSERT_NEQ_FATAL (dds_qget_propnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 2);
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[0]);
    dds_free (value);
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[2], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[2]);
    dds_free (value);
    dds_qunset_prop (g_qos, c_property_names[0]);
    dds_qunset_prop (g_qos, c_property_names[2]);
    CU_ASSERT_FATAL (!dds_qget_propnames (g_qos, &cnt, NULL));
}

CU_Test(ddsc_qos, bproperty, .init=qos_init, .fini=qos_fini)
{
    void * bvalue = NULL;
    size_t size = 0;
    char ** names = NULL;
    uint32_t cnt = 0;

    /* NULLs shouldn't crash and be a noops. */
    CU_ASSERT_FATAL (!dds_qget_bprop (g_qos, NULL, NULL, NULL));
    CU_ASSERT_FATAL (!dds_qget_bprop (g_qos, c_bproperty_names[0], NULL, NULL));
    CU_ASSERT_FATAL (!dds_qget_bprop (g_qos, NULL, &bvalue, &size));
    CU_ASSERT_FATAL (!dds_qget_bprop (NULL, c_bproperty_names[0], &bvalue, &size));

    dds_qset_bprop (g_qos, NULL, NULL, 0);
    dds_qset_bprop (g_qos, NULL, &c_bproperty_values[0], 0);
    dds_qset_bprop (NULL, c_bproperty_names[0], c_bproperty_values[0], 0);

    /* Set null value should succeed */
    dds_qset_bprop (g_qos, c_bproperty_names[0], NULL, 0);
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_bproperty_names[0], &bvalue, &size), 0);
    CU_ASSERT_EQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 0);

    /* Getting after setting, should yield the original input. */
    dds_qset_bprop (g_qos, c_bproperty_names[0], c_bproperty_values[0], 3);
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_bproperty_names[0], &bvalue, &size), 0);
    CU_ASSERT_NEQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 3);
    CU_ASSERT_NEQ_FATAL ((void *) c_bproperty_values[0], NULL);
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[0], size);
    dds_free (bvalue);

    /* Overwrite value for existing binary property (and reset value) */
    dds_qset_bprop (g_qos, c_bproperty_names[0], c_bproperty_values[1], 3);
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_bproperty_names[0], &bvalue, &size), 0);
    CU_ASSERT_NEQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 3);
    CU_ASSERT_NEQ_FATAL ((void *) c_bproperty_values[1], NULL);
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[1], size);
    dds_free (bvalue);
    dds_qset_bprop (g_qos, c_bproperty_names[0], &c_bproperty_values[0], 3);

    /* Set 2nd binary prop and get length */
    dds_qset_bprop (g_qos, c_bproperty_names[1], &c_bproperty_values[1], 3);
    CU_ASSERT_NEQ_FATAL (dds_qget_bpropnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 2);

    /* Set another binary property and get list of property names */
    dds_qset_bprop (g_qos, c_bproperty_names[2], &c_bproperty_values[2], 3);
    CU_ASSERT_NEQ_FATAL (dds_qget_bpropnames (g_qos, &cnt, &names), 0);
    CU_ASSERT_EQ_FATAL (cnt, 3);
    for (uint32_t i = 0; i < cnt; i++)
    {
        CU_ASSERT_STREQ_FATAL (names[i], c_bproperty_names[i]);
        dds_free (names[i]);
    }
    dds_free (names);

    /* Unset a binary property and check if removed */
    dds_qunset_bprop (g_qos, c_bproperty_names[1]);
    CU_ASSERT_FATAL (!dds_qget_bprop (g_qos, c_bproperty_names[1], &bvalue, &size));
    CU_ASSERT_NEQ_FATAL (dds_qget_bpropnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 2);
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_bproperty_names[0], &bvalue, &size), 0);
    CU_ASSERT_NEQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 3);
    CU_ASSERT_NEQ_FATAL ((void *) c_bproperty_values[0], NULL);
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[0], size);
    dds_free (bvalue);
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_bproperty_names[2], &bvalue, &size), 0);
    CU_ASSERT_NEQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 3);
    CU_ASSERT_NEQ_FATAL ((void *) c_bproperty_values[2], NULL);
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[2], size);
    dds_free (bvalue);
    dds_qunset_bprop (g_qos, c_bproperty_names[0]);
    dds_qunset_bprop (g_qos, c_bproperty_names[2]);
    CU_ASSERT_FATAL (!dds_qget_bpropnames (g_qos, &cnt, NULL));
}

CU_Test(ddsc_qos, property_mixed, .init=qos_init, .fini=qos_fini)
{
    char * value = NULL;
    void * bvalue = NULL;
    size_t size = 0;
    uint32_t cnt = 0;

    /* Set property and binary property with same name */
    dds_qset_prop (g_qos, c_property_names[0], c_property_values[0]);
    dds_qset_bprop (g_qos, c_property_names[0], c_bproperty_values[0], 3);

    /* Check property values and count */
    CU_ASSERT_NEQ_FATAL (dds_qget_bprop (g_qos, c_property_names[0], &bvalue, &size), 0);
    CU_ASSERT_NEQ_FATAL (bvalue, NULL);
    CU_ASSERT_EQ_FATAL (size, 3);
    CU_ASSERT_NEQ_FATAL ((void *) c_bproperty_values[0], NULL);
    CU_ASSERT_MEMEQ_FATAL (bvalue, size, c_bproperty_values[0], size);
    dds_free (bvalue);
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[0]);
    dds_free (value);

    CU_ASSERT_NEQ_FATAL (dds_qget_propnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 1);
    CU_ASSERT_NEQ_FATAL (dds_qget_bpropnames (g_qos, &cnt, NULL), 0);
    CU_ASSERT_EQ_FATAL (cnt, 1);

    /* Unset and check */
    dds_qunset_bprop (g_qos, c_property_names[0]);
    CU_ASSERT_FATAL (!dds_qget_bprop (g_qos, c_property_names[0], &bvalue, &size));
    CU_ASSERT_NEQ_FATAL (dds_qget_prop (g_qos, c_property_names[0], &value), 0);
    CU_ASSERT_STREQ_FATAL (value, c_property_values[0]);
    dds_free (value);

    dds_qunset_prop (g_qos, c_property_names[0]);
    CU_ASSERT_FATAL (!dds_qget_prop (g_qos, c_property_names[0], &value));
    CU_ASSERT_FATAL (!dds_qget_propnames (g_qos, &cnt, NULL));
    CU_ASSERT_FATAL (!dds_qget_bpropnames (g_qos, &cnt, NULL));
}

CU_Test(ddsc_qos, type_consistency, .init=qos_init, .fini=qos_fini)
{
    struct pol_type_consistency_enforcement p = { DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION, true, false, true, false, true };

    /* NULLs shouldn't crash and be a noops. */
    dds_qset_type_consistency(NULL,
        g_pol_type_consistency_enforcement.kind,
        g_pol_type_consistency_enforcement.ignore_sequence_bounds,
        g_pol_type_consistency_enforcement.ignore_string_bounds,
        g_pol_type_consistency_enforcement.ignore_member_names,
        g_pol_type_consistency_enforcement.prevent_type_widening,
        g_pol_type_consistency_enforcement.force_type_validation);
    dds_qget_type_consistency(NULL,
        &p.kind,
        &p.ignore_sequence_bounds,
        &p.ignore_string_bounds,
        &p.ignore_member_names,
        &p.prevent_type_widening,
        &p.force_type_validation);
    dds_qget_type_consistency(g_qos, NULL, NULL, NULL, NULL, NULL, NULL);

    /* Getting after setting, should yield the original input. */
    dds_qset_type_consistency(g_qos,
        g_pol_type_consistency_enforcement.kind,
        g_pol_type_consistency_enforcement.ignore_sequence_bounds,
        g_pol_type_consistency_enforcement.ignore_string_bounds,
        g_pol_type_consistency_enforcement.ignore_member_names,
        g_pol_type_consistency_enforcement.prevent_type_widening,
        g_pol_type_consistency_enforcement.force_type_validation);
    dds_qget_type_consistency(g_qos,
        &p.kind,
        &p.ignore_sequence_bounds,
        &p.ignore_string_bounds,
        &p.ignore_member_names,
        &p.prevent_type_widening,
        &p.force_type_validation);
    CU_ASSERT_EQ_FATAL (p.kind, g_pol_type_consistency_enforcement.kind);
    CU_ASSERT_EQ_FATAL (p.ignore_sequence_bounds, g_pol_type_consistency_enforcement.ignore_sequence_bounds);
    CU_ASSERT_EQ_FATAL (p.ignore_string_bounds, g_pol_type_consistency_enforcement.ignore_string_bounds);
    CU_ASSERT_EQ_FATAL (p.ignore_member_names, g_pol_type_consistency_enforcement.ignore_member_names);
    CU_ASSERT_EQ_FATAL (p.prevent_type_widening, g_pol_type_consistency_enforcement.prevent_type_widening);
    CU_ASSERT_EQ_FATAL (p.force_type_validation, g_pol_type_consistency_enforcement.force_type_validation);
}

CU_Test (ddsc_qos, type_consistency_equal)
{
  dds_qos_t *a = dds_create_qos (), *b = dds_create_qos ();
  const dds_type_consistency_kind_t kinds[] = {
    DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION, DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION
  };
  for (size_t i = 0; i < sizeof (kinds) / sizeof (kinds[0]); i++)
  {
    dds_qset_type_consistency (a, kinds[i], false, false, false, false, false);
    dds_qset_type_consistency (b, kinds[i], false, false, false, false, false);
    CU_ASSERT (dds_qos_equal (a, b));
    for (unsigned option = 0; option < 5; option++)
    {
      dds_qset_type_consistency (b, kinds[i], option == 0, option == 1, option == 2, option == 3, option == 4);
      CU_ASSERT_EQ (dds_qos_equal (a, b), kinds[i] == DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION && option != 4);
    }
  }
  dds_qset_type_consistency (b, DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION, false, false, false, false, false);
  CU_ASSERT (!dds_qos_equal (a, b));
  dds_delete_qos (b);
  dds_delete_qos (a);
}

CU_Test (ddsc_qos, reader_type_consistency_normalization)
{
  const dds_entity_t pp = dds_create_participant (DDS_DOMAIN_DEFAULT, NULL, NULL);
  CU_ASSERT_GT_FATAL (pp, 0);
  char topicname[100];
  create_unique_topic_name ("reader_type_consistency_normalization", topicname, sizeof (topicname));
  const dds_entity_t topic = dds_create_topic (pp, &Space_Type1_desc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);
  dds_qos_t *qos = dds_create_qos ();
  dds_qset_type_consistency (qos, DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION, true, true, true, false, true);
  const dds_entity_t reader = dds_create_reader (pp, topic, qos, NULL);
  CU_ASSERT_GT_FATAL (reader, 0);

  /* The normalizer uses the effective setting. The reader reports the requested QoS. */
  const struct ddsi_sertype *sertype;
  CU_ASSERT_EQ_FATAL (dds_get_entity_sertype (reader, &sertype), DDS_RETCODE_OK);
  const struct dds_sertype_default *type = (const struct dds_sertype_default *) sertype;
  CU_ASSERT_EQ (type->normalize_flags, DDS_STREAM_NORMALIZE_FLAG_PREVENT_TYPE_WIDENING | DDS_STREAM_NORMALIZE_FLAG_REQUIRE_FULL_CONSUMPTION);
  CU_ASSERT_EQ_FATAL (dds_get_qos (reader, qos), DDS_RETCODE_OK);
  bool prevent_type_widening = true;
  CU_ASSERT_FATAL (dds_qget_type_consistency (qos, NULL, NULL, NULL, NULL, &prevent_type_widening, NULL));
  CU_ASSERT (!prevent_type_widening);

  dds_delete_qos (qos);
  CU_ASSERT_EQ (dds_delete (pp), DDS_RETCODE_OK);
}

static uint64_t sedp_discovery_qos (dds_entity_t handle, dds_type_consistency_enforcement_qospolicy_t *tce)
{
  struct dds_entity *entity;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (handle, &entity), DDS_RETCODE_OK);
  const ddsi_guid_t *guid = &entity->m_guid;
  uint32_t writer_id = DDSI_ENTITYID_SEDP_BUILTIN_SUBSCRIPTIONS_WRITER;
#ifdef DDS_HAS_TOPIC_DISCOVERY
  if (dds_entity_kind (entity) == DDS_KIND_TOPIC)
  {
    const struct dds_topic *tp = (const struct dds_topic *) entity;
    CU_ASSERT_NEQ_FATAL (tp->m_discovery_entry, NULL);
    guid = &tp->m_discovery_entry->guid;
    writer_id = DDSI_ENTITYID_SEDP_BUILTIN_TOPIC_WRITER;
  }
#endif
  struct ddsi_domaingv * const gv = &entity->m_domain->gv;
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  const ddsi_guid_t ppguid = { .prefix = guid->prefix, .entityid.u = DDSI_ENTITYID_PARTICIPANT };
  struct ddsi_participant * const pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, &ppguid);
  CU_ASSERT_NEQ_FATAL (pp, NULL);
  struct ddsi_writer *wr;
  CU_ASSERT_EQ_FATAL (ddsi_get_builtin_writer (pp, writer_id, &wr), DDS_RETCODE_OK);
  CU_ASSERT_NEQ_FATAL (wr, NULL);

  /* Inspect the serialized announcement before receive-side defaulting can
     hide an omitted policy. Iteration returns the previous sample's loan. */
  bool found = false;
  uint64_t present = 0;
  ddsrt_mutex_lock (&wr->e.lock);
  struct ddsi_whc_sample_iter it;
  struct ddsi_whc_borrowed_sample sample;
  ddsi_whc_sample_iter_init (wr->whc, &it);
  while (ddsi_whc_sample_iter_borrow_next (&it, &sample))
  {
    ddsi_plist_t plist;
    CU_ASSERT_FATAL (ddsi_serdata_to_sample (sample.serdata, &plist, NULL, NULL));
    if (((plist.present & PP_ENDPOINT_GUID) && !memcmp (&plist.endpoint_guid, guid, sizeof (*guid))) ||
        ((plist.present & PP_CYCLONE_TOPIC_GUID) && !memcmp (&plist.topic_guid, guid, sizeof (*guid))))
    {
      CU_ASSERT (!found);
      found = true;
      present = plist.qos.present;
      if (tce && (present & DDSI_QP_TYPE_CONSISTENCY_ENFORCEMENT))
        *tce = plist.qos.type_consistency;
    }
    ddsi_plist_fini (&plist);
  }
  ddsrt_mutex_unlock (&wr->e.lock);
  ddsi_thread_state_asleep (thrst);
  dds_entity_unpin (entity);
  CU_ASSERT_FATAL (found);
  return present;
}

static uint64_t spdp_discovery_qos (dds_entity_t participant)
{
  struct dds_entity *entity;
  CU_ASSERT_EQ_FATAL (dds_entity_pin (participant, &entity), DDS_RETCODE_OK);
  struct ddsi_domaingv * const gv = &entity->m_domain->gv;
  struct ddsi_thread_state * const thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  struct ddsi_participant * const pp = ddsi_entidx_lookup_participant_guid (gv->entity_index, &entity->m_guid);
  CU_ASSERT_NEQ_FATAL (pp, NULL);
  ddsi_plist_t plist;
  ddsrt_mutex_lock (&pp->e.lock);
  const bool decoded = pp->spdp_serdata && ddsi_serdata_to_sample (pp->spdp_serdata, &plist, NULL, NULL);
  ddsrt_mutex_unlock (&pp->e.lock);
  ddsi_thread_state_asleep (thrst);
  dds_entity_unpin (entity);
  CU_ASSERT_FATAL (decoded);
  const uint64_t present = plist.qos.present;
  ddsi_plist_fini (&plist);
  return present;
}

static void check_reader_type_consistency (const dds_type_consistency_enforcement_qospolicy_t *tce, bool allow_coercion, bool force_validation)
{
  CU_ASSERT_EQ (tce->kind, allow_coercion ? DDS_TYPE_CONSISTENCY_ALLOW_TYPE_COERCION : DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION);
  CU_ASSERT_EQ (tce->ignore_sequence_bounds, allow_coercion);
  CU_ASSERT_EQ (tce->ignore_string_bounds, allow_coercion);
  CU_ASSERT_EQ (tce->ignore_member_names, false);
  CU_ASSERT_EQ (tce->prevent_type_widening, !allow_coercion);
  CU_ASSERT_EQ (tce->force_type_validation, force_validation);
}

static void check_reader_discovery_qos (const char *config, uint64_t forced)
{
  char *conf = ddsrt_expand_envvars (config, 0);
  const dds_entity_t domain = dds_create_domain (0, conf);
  dds_free (conf);
  CU_ASSERT_GT_FATAL (domain, 0);
  const dds_entity_t participant = dds_create_participant (0, NULL, NULL);
  CU_ASSERT_GT_FATAL (participant, 0);
  char topicname[100];
  create_unique_topic_name ("reader_discovery_type_consistency", topicname, sizeof (topicname));
  const dds_entity_t topic = dds_create_topic (participant, &Space_Type1_desc, topicname, NULL, NULL);
  CU_ASSERT_GT_FATAL (topic, 0);

  /* At the RTPS default lease (100 s), SPDP must omit the lease even if
     liveliness was selected. Empty participant user data can be forced. */
  const uint64_t spdp = spdp_discovery_qos (participant);
  CU_ASSERT_EQ (spdp & (DDSI_QP_USER_DATA | DDSI_QP_LIVELINESS), forced & DDSI_QP_USER_DATA);
#ifdef DDS_HAS_TOPIC_DISCOVERY
  const uint64_t topic_policies = DDSI_QP_TOPIC_DATA | DDSI_QP_DEADLINE | DDSI_QP_DURABILITY;
  CU_ASSERT_EQ (sedp_discovery_qos (topic, NULL) & topic_policies, forced & topic_policies);
#endif

  const uint64_t tce_bit = DDSI_QP_TYPE_CONSISTENCY_ENFORCEMENT;
  const uint64_t checked = tce_bit | DDSI_QP_DEADLINE | DDSI_QP_DURABILITY | DDSI_QP_LATENCY_BUDGET;
  for (int i = 0; i < 3; i++)
  {
    const bool allow_coercion = (i == 0);
    const bool force_validation = (i == 2);
    dds_qos_t *qos = dds_create_qos ();
    if (!allow_coercion)
      dds_qset_type_consistency (qos, DDS_TYPE_CONSISTENCY_DISALLOW_TYPE_COERCION, false, false, false, true, force_validation);
    if (i == 1)
      dds_qset_latency_budget (qos, DDS_MSECS (1));
    const dds_entity_t reader = dds_create_reader (participant, topic, allow_coercion ? NULL : qos, NULL);
    CU_ASSERT_GT_FATAL (reader, 0);

    dds_type_consistency_enforcement_qospolicy_t tce;
    CU_ASSERT_EQ_FATAL (dds_get_qos (reader, qos), DDS_RETCODE_OK);
    CU_ASSERT_FATAL (dds_qget_type_consistency (qos, &tce.kind, &tce.ignore_sequence_bounds, &tce.ignore_string_bounds,
      &tce.ignore_member_names, &tce.prevent_type_widening, &tce.force_type_validation));
    check_reader_type_consistency (&tce, allow_coercion, force_validation);

    const uint64_t present = sedp_discovery_qos (reader, &tce);
    /* A policy differing from the discovery default is always sent. */
    const uint64_t changed = ((allow_coercion || force_validation) ? tce_bit : 0) | (i == 1 ? DDSI_QP_LATENCY_BUDGET : 0);
    CU_ASSERT_EQ (present & checked, (forced | changed) & checked);
    if (present & tce_bit)
      check_reader_type_consistency (&tce, allow_coercion, force_validation);
    dds_delete_qos (qos);
    CU_ASSERT_EQ_FATAL (dds_delete (reader), DDS_RETCODE_OK);
  }
  CU_ASSERT_EQ_FATAL (dds_delete (domain), DDS_RETCODE_OK);
}

CU_Test (ddsc_qos, reader_discovery_type_consistency)
{
#ifdef DDS_HAS_TOPIC_DISCOVERY
#define TOPIC_DISCOVERY "<EnableTopicDiscoveryEndpoints>true</EnableTopicDiscoveryEndpoints>"
#else
#define TOPIC_DISCOVERY ""
#endif
#define BASE_CONFIG "${CYCLONEDDS_URI}${CYCLONEDDS_URI:+,}<Discovery><Tag>${CYCLONEDDS_PID}</Tag><LeaseDuration>100 s</LeaseDuration>" TOPIC_DISCOVERY "</Discovery>"
#define PUBLISH_QOS(value) BASE_CONFIG "<Compatibility><ExplicitlyPublishQosSetToDefault>" value "</ExplicitlyPublishQosSetToDefault></Compatibility>"
  check_reader_discovery_qos (BASE_CONFIG, DDSI_QP_TYPE_CONSISTENCY_ENFORCEMENT);
  check_reader_discovery_qos (PUBLISH_QOS ("false"), 0);
  check_reader_discovery_qos (PUBLISH_QOS ("true"), UINT64_MAX);
  check_reader_discovery_qos (PUBLISH_QOS ("dl"), DDSI_QP_DEADLINE);
  check_reader_discovery_qos (PUBLISH_QOS ("tce,dl"), DDSI_QP_TYPE_CONSISTENCY_ENFORCEMENT | DDSI_QP_DEADLINE);
  check_reader_discovery_qos (PUBLISH_QOS ("ud,ll,td"), DDSI_QP_USER_DATA | DDSI_QP_LIVELINESS | DDSI_QP_TOPIC_DATA);
#undef PUBLISH_QOS
#undef BASE_CONFIG
#undef TOPIC_DISCOVERY
}
