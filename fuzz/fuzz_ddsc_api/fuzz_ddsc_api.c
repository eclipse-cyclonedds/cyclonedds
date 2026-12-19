/*
 * fuzz_ddsc_api.c — stateful-sequence harness over the CycloneDDS public (ddsc) API.
 *
 * Threat model: the ddsc runtime layer (dds_rhc_default, dds_entity, dds_write,
 * dds_reader, dds_topic, dds_qos, dds_serdata_default) is the data path that
 * remote DDS data flows through after the wire layer (ddsi) accepts and
 * decodes it. No existing OSS-Fuzz harness drives this layer: per-target
 * coverage reports (2026-11-27) show the whole module at 0% with 0 covered
 * functions, ~7,000 dark lines. This harness drives the public API as an
 * application would: create participant -> topics/readers/writers with fuzzed
 * QoS -> write samples -> read/take/conditions/dispose -> delete entities.
 *
 * The input is a bounded op sequence: byte 0 seeds the sample/QoS content,
 * byte 1 is the op count (<= 16), and the remaining bytes are op selectors and
 * parameters. All strings and sequences derived from fuzz data are bounded;
 * every sample's dynamic content is freed through the CDR stream ops, so the
 * harness leaks nothing across iterations. The domain uses <Transport>none</Transport>
 * (a configuration validated by the in-tree ddsc tests) so no sockets are
 * involved; endpoints inside the participant still match and deliver locally.
 *
 * Expected bug classes: memory safety (QoS validation, history/rhc indexing,
 * serdata serialization), logic and assertion violations (QoS consistency,
 * instance management), leaks.
 */

#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <dds/dds.h>
#include <dds/cdr/dds_cdrstream.h>
#include <dds/ddsrt/heap.h>
#include <dds/ddsrt/time.h>

#include "ddsc_api_types.h"

static const struct dds_cdrstream_allocator *const al = &dds_cdrstream_default_allocator;

static const char *domain_config =
  "<CycloneDDS><Domain Id=\"any\">"
  "<General><Transport>none</Transport><AllowMulticast>false</AllowMulticast></General>"
  "<Discovery><EnableTopicDiscoveryEndpoints>false</EnableTopicDiscoveryEndpoints></Discovery>"
  "</Domain></CycloneDDS>";

#define DOMAIN_ID 6
#define MAX_TOPICS 4
#define MAX_READERS 4
#define MAX_WRITERS 4
#define MAX_CONDS 4
#define MAX_OPS 16
#define LOAN_N 16

/* --- bounded input consumption ---------------------------------------- */

struct src {
  const uint8_t *d;
  size_t rem;
};

static uint8_t take8(struct src *s)
{
  if (s->rem == 0)
    return 0;
  uint8_t v = s->d[0];
  s->d++; s->rem--;
  return v;
}

static uint16_t take16(struct src *s)
{
  uint16_t v = (uint16_t) (take8(s) << 8);
  return (uint16_t) (v | take8(s));
}

static uint32_t take32(struct src *s)
{
  uint32_t v = (uint32_t) take16(s) << 16;
  return v | take16(s);
}

/* consume up to cap-1 bytes, NUL-terminated, into an inline char array */
static void take_strbuf(char *dst, size_t cap, struct src *s)
{
  size_t n = take8(s) % cap;
  if (n > s->rem)
    n = s->rem;
  if (n)
    memcpy(dst, s->d, n);
  dst[n] = '\0';
  s->d += n; s->rem -= n;
}

/* consume up to maxlen bytes, NUL-terminated, as a heap string */
static char *take_str(struct src *s, size_t maxlen)
{
  size_t n = take8(s) % (maxlen + 1);
  if (n > s->rem)
    n = s->rem;
  char *p = ddsrt_malloc(n + 1);
  if (n)
    memcpy(p, s->d, n);
  p[n] = '\0';
  s->d += n; s->rem -= n;
  return p;
}

/* --- fuzzed QoS -------------------------------------------------------- */

static const dds_duration_t dur_tab[] = {
  0, DDS_MSECS(1), DDS_MSECS(10), DDS_MSECS(100), DDS_SECS(1), DDS_SECS(10)
};

static dds_duration_t take_dur(struct src *s)
{
  return dur_tab[take8(s) % (sizeof (dur_tab) / sizeof (dur_tab[0]))];
}

static dds_qos_t *mkqos(struct src *s)
{
  dds_qos_t *q = dds_create_qos();
  unsigned nitems = take8(s) % 8u + 1u;
  for (unsigned i = 0; i < nitems && s->rem > 0; i++) {
    switch (take8(s) % 16) {
      case 0: { /* reliability */
        dds_reliability_kind_t k = (take8(s) & 1) ? DDS_RELIABILITY_RELIABLE : DDS_RELIABILITY_BEST_EFFORT;
        dds_qset_reliability(q, k, take_dur(s));
        break;
      }
      case 1:
        dds_qset_durability(q, (dds_durability_kind_t) (take8(s) % 4));
        break;
      case 2: { /* history */
        dds_history_kind_t k = (take8(s) & 1) ? DDS_HISTORY_KEEP_LAST : DDS_HISTORY_KEEP_ALL;
        dds_qset_history(q, k, (int32_t) (take8(s) % 64 + 1));
        break;
      }
      case 3: { /* resource limits */
        dds_qset_resource_limits(q, (int32_t) (take8(s) % 64 + 1), (int32_t) (take8(s) % 64 + 1), (int32_t) (take8(s) % 64 + 1));
        break;
      }
      case 4: {
        switch (take8(s) % 4) {
          case 0: dds_qset_deadline(q, take_dur(s)); break;
          case 1: dds_qset_lifespan(q, take_dur(s)); break;
          case 2: dds_qset_latency_budget(q, take_dur(s)); break;
          default: dds_qset_time_based_filter(q, take_dur(s)); break;
        }
        break;
      }
      case 5: { /* ownership */
        dds_ownership_kind_t k = (dds_ownership_kind_t) (take8(s) % 3);
        dds_qset_ownership(q, k);
        if (k == DDS_OWNERSHIP_EXCLUSIVE)
          dds_qset_ownership_strength(q, (int32_t) take8(s));
        break;
      }
      case 6: { /* liveliness */
        dds_liveliness_kind_t k = (dds_liveliness_kind_t) (take8(s) % 3);
        dds_qset_liveliness(q, k, take_dur(s));
        break;
      }
      case 7: { /* partition: 1..3 bounded strings */
        char *parts[3];
        uint32_t n = take8(s) % 3 + 1;
        for (uint32_t j = 0; j < n; j++)
          parts[j] = take_str(s, 24);
        dds_qset_partition(q, n, (const char **) parts);
        for (uint32_t j = 0; j < n; j++)
          ddsrt_free(parts[j]);
        break;
      }
      case 8: { /* user/topic/group data blobs */
        void *blob = NULL;
        size_t n = take8(s) % 33;
        if (n > s->rem)
          n = s->rem;
        if (n) {
          blob = ddsrt_malloc(n);
          memcpy(blob, s->d, n);
          s->d += n; s->rem -= n;
        }
        switch (take8(s) % 3) {
          case 0: dds_qset_userdata(q, blob, (size_t) n); break;
          case 1: dds_qset_topicdata(q, blob, (size_t) n); break;
          default: dds_qset_groupdata(q, blob, (size_t) n); break;
        }
        ddsrt_free(blob);
        break;
      }
      case 9:
        dds_qset_presentation(q, (dds_presentation_access_scope_kind_t) (take8(s) % 3), take8(s) & 1, take8(s) & 1);
        break;
      case 10:
        dds_qset_destination_order(q, (dds_destination_order_kind_t) (take8(s) & 1));
        break;
      case 11: { /* reader data lifecycle */
        dds_duration_t a = take_dur(s), b = take_dur(s);
        dds_qset_reader_data_lifecycle(q, a, b);
        break;
      }
      case 12:
        dds_qset_writer_data_lifecycle(q, take8(s) & 1);
        break;
      case 13: { /* type consistency */
        dds_type_consistency_kind_t k = (dds_type_consistency_kind_t) (take8(s) % 5);
        bool force = take8(s) & 1, ignore = take8(s) & 1;
        dds_qset_type_consistency(q, k, force, ignore, ignore, ignore, ignore);
        break;
      }
      case 14: { /* data representation */
        uint32_t repr = take8(s) & 1 ? (uint32_t) DDS_DATA_REPRESENTATION_XCDR1 : (uint32_t) DDS_DATA_REPRESENTATION_XCDR2;
        if (take8(s) & 1)
          repr |= (uint32_t) DDS_DATA_REPRESENTATION_XCDR1;
        if (take8(s) & 1)
          repr |= (uint32_t) DDS_DATA_REPRESENTATION_XCDR2;
        dds_qset_data_representation(q, 1, (dds_data_representation_id_t[]) { (dds_data_representation_id_t) repr });
        break;
      }
      default: { /* misc writer/entity knobs */
        switch (take8(s) % 4) {
          case 0: dds_qset_ignorelocal(q, (dds_ignorelocal_kind_t) (take8(s) % 3)); break;
          case 1: dds_qset_transport_priority(q, (int32_t) take8(s)); break;
          case 2: dds_qset_writer_batching(q, take8(s) & 1); break;
          default: {
            char *nm = take_str(s, 24);
            dds_qset_entity_name(q, nm);
            ddsrt_free(nm);
            break;
          }
        }
        break;
      }
    }
  }
  return q;
}

/* --- fuzzed samples (freed via CDR stream ops) -------------------------- */

static void fill_point(Fuzz_Point *p, struct src *s)
{
  memset(p, 0, sizeof (*p));
  p->x = (int32_t) take32(s);
  p->y = (int32_t) take32(s);
}

static void fill_msg(Fuzz_Msg *m, struct src *s)
{
  memset(m, 0, sizeof (*m));
  m->id = (int32_t) take32(s);
  take_strbuf(m->text, sizeof (m->text), s);
  uint32_t n = take8(s) % 16u;
  m->vals._maximum = n;
  m->vals._length = n;
  m->vals._release = true;
  if (n) {
    m->vals._buffer = ddsrt_malloc(n * sizeof (int32_t));
    for (uint32_t j = 0; j < n; j++)
      m->vals._buffer[j] = (int32_t) take32(s);
  }
  union { double d; uint64_t u; } conv;
  conv.u = take32(s);
  conv.u = (conv.u << 32) | take32(s);
  m->w = conv.d;
}

static void fill_switch(Fuzz_SwitchVal *u, struct src *s)
{
  memset(u, 0, sizeof (*u));
  static const int32_t dsc[3] = { 0, 1, 5 }; /* 5 hits the default case */
  u->_d = dsc[take8(s) % 3];
  switch (u->_d) {
    case 0: u->_u.a = (int32_t) take32(s); break;
    case 1: u->_u.b = (float) take32(s); break;
    default: take_strbuf(u->_u.c, sizeof (u->_u.c), s); break;
  }
}

static void fill_complex(Fuzz_Complex *c, struct src *s)
{
  memset(c, 0, sizeof (*c));
  c->key = take32(s);
  fill_msg(&c->inner, s);
  fill_point(&c->p, s);
  fill_switch(&c->sw, s);
}

/* free the dynamic content of a filled sample; SwitchVal holds only inline
   scalars/char arrays, so it has nothing to free */
static void free_point(Fuzz_Point *p)      { dds_stream_free_sample(p, al, Fuzz_Point_desc.m_ops); }
static void free_msg(Fuzz_Msg *m)          { dds_stream_free_sample(m, al, Fuzz_Msg_desc.m_ops); }
static void free_switch(Fuzz_SwitchVal *u) { (void) u; }
static void free_complex(Fuzz_Complex *c)  { dds_stream_free_sample(c, al, Fuzz_Complex_desc.m_ops); }

/* type table: descriptors and their sample builders/free-ers */
struct td {
  const dds_topic_descriptor_t *desc;
  size_t size;
  void (*fill) (void *, struct src *);
  void (*freeit) (void *);
};

static const struct td types[3] = {
  { &Fuzz_Point_desc,   sizeof (Fuzz_Point),   (void (*) (void *, struct src *)) fill_point,   (void (*) (void *)) free_point },
  { &Fuzz_Msg_desc,     sizeof (Fuzz_Msg),     (void (*) (void *, struct src *)) fill_msg,     (void (*) (void *)) free_msg },
  { &Fuzz_Complex_desc, sizeof (Fuzz_Complex), (void (*) (void *, struct src *)) fill_complex, (void (*) (void *)) free_complex }
};

#define NTYPES 3


/* --- entity registry (bounded slots, replaced round-robin) -------------- */

struct ents {
  dds_entity_t topics[MAX_TOPICS];
  dds_entity_t readers[MAX_READERS];
  dds_entity_t writers[MAX_WRITERS];
  dds_entity_t conds[MAX_CONDS];
  uint8_t ttype[MAX_TOPICS]; /* type index per topic slot */
  uint8_t wtype[MAX_WRITERS]; /* type index per writer slot */
  unsigned ntopics, nreaders, nwriters, nconds;
};

static bool qfilter_ret;

static bool qfilter(const void *sample)
{
  (void) sample;
  return qfilter_ret;
}

/* store e in a round-robin slot; the displaced entity is deleted first; returns slot index */
static unsigned slot_put(dds_entity_t *arr, unsigned *n, unsigned cap, dds_entity_t e, struct src *s)
{
  unsigned i = (unsigned) take8(s) % cap;
  if (i < *n && arr[i] > 0)
    dds_delete(arr[i]);
  arr[i] = e;
  if (*n <= i)
    *n = i + 1;
  return i;
}

static dds_entity_t pick(const dds_entity_t *arr, unsigned n, struct src *s)
{
  unsigned i = take8(s) % (n ? n : 1u);
  return n ? arr[i] : 0;
}

static unsigned picki(unsigned n, struct src *s)
{
  return n ? take8(s) % n : 0;
}

static dds_entity_t pick_topic(const struct ents *e, struct src *s, uint8_t *ti)
{
  unsigned i = e->ntopics ? take8(s) % e->ntopics : 0;
  if (ti)
    *ti = e->ttype[i];
  return e->ntopics ? e->topics[i] : 0;
}

/* copy up to 8*64 bytes of fuzz data into a scratch buffer for sample fills */
static size_t take_bytes(struct src *s, uint8_t *buf, size_t cap8)
{
  size_t n = take8(s) % cap8;
  for (size_t j = 0; j < n; j++) {
    size_t c = s->rem < 8 ? s->rem : 8;
    memcpy(buf + j * 8, s->d, c);
    s->d += c; s->rem -= c;
    if (s->rem == 0)
      break;
  }
  return n;
}

/* --- op dispatch -------------------------------------------------------- */

static void do_op(unsigned op, dds_entity_t pp, struct ents *e, struct src *s)
{
  switch (op % 16) {
    case 0: { /* create topic */
      uint8_t ti = take8(s) % NTYPES;
      char *name = take_str(s, 32);
      dds_qos_t *q = mkqos(s);
      dds_entity_t t = dds_create_topic(pp, types[ti].desc, name, q, NULL);
      dds_delete_qos(q);
      ddsrt_free(name);
      if (t > 0) {
        unsigned i = take8(s) % MAX_TOPICS;
        if (i < e->ntopics && e->topics[i] > 0)
          dds_delete(e->topics[i]);
        e->topics[i] = t;
        e->ttype[i] = ti;
        if (e->ntopics <= i)
          e->ntopics = i + 1;
      }
      break;
    }
    case 1: { /* create reader */
      dds_entity_t t = pick_topic(e, s, NULL);
      if (t <= 0) break;
      dds_qos_t *q = mkqos(s);
      dds_entity_t r = dds_create_reader(pp, t, q, NULL);
      dds_delete_qos(q);
      if (r > 0)
        slot_put(e->readers, &e->nreaders, MAX_READERS, r, s);
      break;
    }
    case 2: { /* create writer */
      uint8_t ti;
      dds_entity_t t = pick_topic(e, s, &ti);
      if (t <= 0) break;
      dds_qos_t *q = mkqos(s);
      dds_entity_t w = dds_create_writer(pp, t, q, NULL);
      dds_delete_qos(q);
      if (w > 0) {
        unsigned i = slot_put(e->writers, &e->nwriters, MAX_WRITERS, w, s);
        e->wtype[i] = ti;
      }
      break;
    }
    case 3: { /* write a fuzzed sample matching the writer's topic type */
      unsigned wi = picki(e->nwriters, s);
      dds_entity_t w = e->nwriters ? e->writers[wi] : 0;
      if (w <= 0) break;
      uint8_t ti = e->wtype[wi];
      uint8_t buf[640];
      memset(buf, 0, sizeof (buf));
      struct src bs = { buf, sizeof (buf) };
      (void) take_bytes(s, buf, 64);
      types[ti].fill(buf, &bs);
      (void) dds_write(w, buf);
      types[ti].freeit(buf);
      break;
    }
    case 4: { /* read or take */
      dds_entity_t r = pick(e->readers, e->nreaders, s);
      if (r <= 0) break;
      bool take = take8(s) & 1;
      void *buf[LOAN_N] = { NULL };
      dds_sample_info_t si[LOAN_N];
      dds_return_t n = take ? dds_take(r, buf, si, LOAN_N, LOAN_N) : dds_read(r, buf, si, LOAN_N, LOAN_N);
      if (n > 0)
        dds_return_loan(r, buf, (int32_t) n);
      break;
    }
    case 5: { /* read condition */
      dds_entity_t r = pick(e->readers, e->nreaders, s);
      if (r <= 0) break;
      uint32_t mask = (uint32_t) take16(s) & (DDS_ANY_SAMPLE_STATE | DDS_ANY_VIEW_STATE | DDS_ANY_INSTANCE_STATE);
      dds_entity_t c = dds_create_readcondition(r, mask);
      if (c > 0)
        slot_put(e->conds, &e->nconds, MAX_CONDS, c, s);
      break;
    }
    case 6: { /* query condition with fuzzed filter outcome */
      dds_entity_t r = pick(e->readers, e->nreaders, s);
      if (r <= 0) break;
      qfilter_ret = take8(s) & 1;
      uint32_t mask = (uint32_t) take16(s) & (DDS_ANY_SAMPLE_STATE | DDS_ANY_VIEW_STATE | DDS_ANY_INSTANCE_STATE);
      dds_entity_t c = dds_create_querycondition(r, mask, qfilter);
      if (c > 0)
        slot_put(e->conds, &e->nconds, MAX_CONDS, c, s);
      break;
    }
    case 7: { /* waitset with bounded wait */
      dds_entity_t ws = dds_create_waitset(pp);
      if (ws <= 0) break;
      unsigned attach = take8(s) % 3u + 1u;
      for (unsigned j = 0; j < attach; j++) {
        dds_entity_t c = pick(e->conds, e->nconds, s);
        if (c > 0)
          dds_waitset_attach(ws, c, (dds_attach_t) (uintptr_t) c);
      }
      dds_attach_t xs[4];
      (void) dds_waitset_wait(ws, xs, 4, take_dur(s));
      dds_delete(ws);
      break;
    }
    case 8: { /* dispose / unregister / writedispose with a key sample */
      unsigned wi = picki(e->nwriters, s);
      dds_entity_t w = e->nwriters ? e->writers[wi] : 0;
      if (w <= 0) break;
      uint8_t ti = e->wtype[wi];
      uint8_t buf[640];
      memset(buf, 0, sizeof (buf));
      struct src bs = { buf, sizeof (buf) };
      (void) take_bytes(s, buf, 8);
      types[ti].fill(buf, &bs); /* keys are what matters; full fill keeps layouts honest */
      switch (take8(s) % 3) {
        case 0: (void) dds_dispose(w, buf); break;
        case 1: (void) dds_unregister_instance(w, buf); break;
        default: (void) dds_writedispose(w, buf); break;
      }
      types[ti].freeit(buf);
      break;
    }
    case 9: { /* set_qos on an existing entity */
      dds_entity_t pool[4];
      unsigned np = 0;
      for (unsigned j = 0; j < e->ntopics && np < 4; j++) pool[np++] = e->topics[j];
      for (unsigned j = 0; j < e->nreaders && np < 4; j++) pool[np++] = e->readers[j];
      for (unsigned j = 0; j < e->nwriters && np < 4; j++) pool[np++] = e->writers[j];
      dds_entity_t en = pick(pool, np, s);
      if (en <= 0) break;
      dds_qos_t *q = mkqos(s);
      (void) dds_set_qos(en, q);
      dds_delete_qos(q);
      break;
    }
    case 10: { /* delete an entity */
      unsigned w = take8(s) % 3;
      if (w == 0 && e->ntopics) {
        unsigned i = take8(s) % e->ntopics;
        dds_delete(e->topics[i]);
        e->topics[i] = 0;
      } else if (w == 1 && e->nreaders) {
        unsigned i = take8(s) % e->nreaders;
        dds_delete(e->readers[i]);
        e->readers[i] = 0;
      } else if (e->nwriters) {
        unsigned i = take8(s) % e->nwriters;
        dds_delete(e->writers[i]);
        e->writers[i] = 0;
      }
      break;
    }
    case 11: { /* matched subscriptions/publications */
      dds_entity_t en = take8(s) & 1 ? pick(e->writers, e->nwriters, s) : pick(e->readers, e->nreaders, s);
      if (en <= 0) break;
      dds_instance_handle_t mh[8];
      if (take8(s) & 1)
        (void) dds_get_matched_subscriptions(en, mh, 8);
      else
        (void) dds_get_matched_publications(en, mh, 8);
      break;
    }
    case 12: { /* liveliness / acks */
      dds_entity_t w = pick(e->writers, e->nwriters, s);
      if (w <= 0) break;
      if (take8(s) & 1)
        (void) dds_assert_liveliness(w);
      else
        (void) dds_wait_for_acks(w, take_dur(s));
      break;
    }
    case 13: { /* per-instance operations */
      dds_entity_t r = pick(e->readers, e->nreaders, s);
      if (r <= 0) break;
      dds_instance_handle_t ih = 0;
      void *buf[4] = { NULL };
      dds_sample_info_t si[4];
      dds_return_t n = dds_take(r, buf, si, 4, 4);
      if (n > 0) {
        ih = si[0].instance_handle;
        dds_return_loan(r, buf, (int32_t) n);
      }
      if (ih != 0) {
        if (take8(s) & 1) {
          void *b2[4] = { NULL };
          (void) dds_take_instance(r, b2, si, 4, 4, ih);
          if (b2[0] != NULL)
            dds_return_loan(r, b2, 4);
        } else {
          uint8_t ks[64];
          memset(ks, 0, sizeof (ks));
          (void) dds_instance_get_key(r, ih, ks);
        }
      }
      break;
    }
    case 14: { /* write with timestamp, matching the writer's type */
      unsigned wi = picki(e->nwriters, s);
      dds_entity_t w = e->nwriters ? e->writers[wi] : 0;
      if (w <= 0) break;
      uint8_t ti = e->wtype[wi];
      uint8_t buf[640];
      memset(buf, 0, sizeof (buf));
      struct src bs = { buf, sizeof (buf) };
      (void) take_bytes(s, buf, 64);
      types[ti].fill(buf, &bs);
      (void) dds_write_ts(w, buf, (dds_time_t) take32(s));
      types[ti].freeit(buf);
      break;
    }
    default: { /* find topic by name */
      dds_entity_t t = pick_topic(e, s, NULL);
      if (t <= 0) break;
      char *name = take_str(s, 32);
      (void) dds_find_topic_scoped(take8(s) & 1 ? DDS_FIND_SCOPE_LOCAL_DOMAIN : DDS_FIND_SCOPE_PARTICIPANT, pp, name, DDS_MSECS(10));
      ddsrt_free(name);
      break;
    }
  }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
  if (size < 4)
    return 0;

  /* explicit domain per input, torn down fully at the end; Transport none
     keeps it socket-free and local-only */
  dds_entity_t dom = dds_create_domain(DOMAIN_ID, domain_config);
  if (dom <= 0)
    return 0;
  dds_entity_t pp = dds_create_participant(DOMAIN_ID, NULL, NULL);
  if (pp <= 0) {
    dds_delete(dom);
    return 0;
  }

  struct ents e;
  memset(&e, 0, sizeof (e));
  struct src s = { data + 2, size - 2 };
  unsigned nops = (unsigned) (data[1] & 15u) + 1u;
  qfilter_ret = (data[0] & 1) != 0;

  for (unsigned i = 0; i < nops && s.rem > 0; i++)
    do_op(take8(&s), pp, &e, &s);

  dds_delete(pp);
  dds_delete(dom);
  return 0;
}
