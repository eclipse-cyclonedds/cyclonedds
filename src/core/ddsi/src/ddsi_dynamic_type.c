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
#include <stdlib.h>
#include <string.h>
#include "dds/dds.h"
#include "dds/ddsrt/heap.h"
#include "dds/ddsrt/md5.h"
#include "dds/ddsrt/string.h"
#include "dds/ddsi/ddsi_entity.h"
#include "dds/ddsi/ddsi_typelib.h"
#include "dds/ddsi/ddsi_dynamic_type.h"
#include "dds/ddsi/ddsi_proxy_endpoint.h"
#include "ddsi__entity.h"
#include "ddsi__xt_impl.h"
#include "ddsi__typewrap.h"
#include "ddsi__dynamic_type.h"
#include "ddsi__endpoint_match.h"
#include "ddsi__thread.h"

static dds_return_t dynamic_type_mark_completing_locked (struct ddsi_type **type);

/* Completion can canonicalize a newly constructed object to an existing type.
   Keep those old shells alive until the walk succeeds, then drop the owned
   XTypes graph they no longer need while preserving the forwarding record. */
struct dynamic_type_replaced_node {
  struct ddsi_type *type;
  struct dynamic_type_replaced_node *next;
};

struct dynamic_type_finalize_state {
  struct ddsrt_hh *visited;
  struct dynamic_type_replaced_node *replaced;
  bool validation_deferred;
};

static dds_return_t dynamic_type_finalize_locked (struct ddsi_type **type, struct dynamic_type_finalize_state *state);

/* Completion is split in two walks.  The mark pass performs local finalization
   such as enum defaults before any TypeIdentifier is hashed.  The finalize pass
   can then assign IDs and register dependencies while safely cutting recursion
   with the COMPLETING state. */
static dds_return_t dynamic_type_mark_deps_completing_locked (struct ddsi_type *type)
{
  dds_return_t ret = DDS_RETCODE_OK;
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ALIAS:
      ret = dynamic_type_mark_completing_locked (&type->xt._u.alias.related_type);
      break;
    case DDS_XTypes_TK_SEQUENCE:
      ret = dynamic_type_mark_completing_locked (&type->xt._u.seq.c.element_type);
      break;
    case DDS_XTypes_TK_ARRAY:
      ret = dynamic_type_mark_completing_locked (&type->xt._u.array.c.element_type);
      break;
    case DDS_XTypes_TK_MAP:
      if ((ret = dynamic_type_mark_completing_locked (&type->xt._u.map.key_type)) == DDS_RETCODE_OK)
        ret = dynamic_type_mark_completing_locked (&type->xt._u.map.c.element_type);
      break;
    case DDS_XTypes_TK_STRUCTURE:
      if (type->xt._u.structure.base_type && (ret = dynamic_type_mark_completing_locked (&type->xt._u.structure.base_type)) != DDS_RETCODE_OK)
        break;
      for (uint32_t m = 0; m < type->xt._u.structure.members.length && ret == DDS_RETCODE_OK; m++)
        ret = dynamic_type_mark_completing_locked (&type->xt._u.structure.members.seq[m].type);
      break;
    case DDS_XTypes_TK_UNION:
      if ((ret = dynamic_type_mark_completing_locked (&type->xt._u.union_type.disc_type)) != DDS_RETCODE_OK)
        break;
      for (uint32_t m = 0; m < type->xt._u.union_type.members.length && ret == DDS_RETCODE_OK; m++)
        ret = dynamic_type_mark_completing_locked (&type->xt._u.union_type.members.seq[m].type);
      break;
    default:
      break;
  }
  return ret;
}

static dds_return_t dynamic_type_finalize_deps_locked (struct ddsi_type *type, struct dynamic_type_finalize_state *state)
{
  dds_return_t ret = DDS_RETCODE_OK;
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ALIAS:
      ret = dynamic_type_finalize_locked (&type->xt._u.alias.related_type, state);
      break;
    case DDS_XTypes_TK_SEQUENCE:
      ret = dynamic_type_finalize_locked (&type->xt._u.seq.c.element_type, state);
      break;
    case DDS_XTypes_TK_ARRAY:
      ret = dynamic_type_finalize_locked (&type->xt._u.array.c.element_type, state);
      break;
    case DDS_XTypes_TK_MAP:
      if ((ret = dynamic_type_finalize_locked (&type->xt._u.map.key_type, state)) == DDS_RETCODE_OK)
        ret = dynamic_type_finalize_locked (&type->xt._u.map.c.element_type, state);
      break;
    case DDS_XTypes_TK_STRUCTURE:
      if (type->xt._u.structure.base_type && (ret = dynamic_type_finalize_locked (&type->xt._u.structure.base_type, state)) != DDS_RETCODE_OK)
        break;
      for (uint32_t m = 0; m < type->xt._u.structure.members.length && ret == DDS_RETCODE_OK; m++)
        ret = dynamic_type_finalize_locked (&type->xt._u.structure.members.seq[m].type, state);
      break;
    case DDS_XTypes_TK_UNION:
      if ((ret = dynamic_type_finalize_locked (&type->xt._u.union_type.disc_type, state)) != DDS_RETCODE_OK)
        break;
      for (uint32_t m = 0; m < type->xt._u.union_type.members.length && ret == DDS_RETCODE_OK; m++)
        ret = dynamic_type_finalize_locked (&type->xt._u.union_type.members.seq[m].type, state);
      break;
    default:
      break;
  }
  return ret;
}

static void dynamic_type_abort_deps_locked (struct ddsi_type *type, struct ddsrt_hh *visited);

static void dynamic_type_abort_dep_locked (struct ddsi_type *type, struct ddsrt_hh *visited)
{
  if (type == NULL || !ddsi_typeid_is_none (&type->xt.id) ||
      (type->state != DDSI_TYPE_CONSTRUCTING && type->state != DDSI_TYPE_COMPLETING && type->state != DDSI_TYPE_INVALID))
    return;
  dynamic_type_abort_deps_locked (type, visited);
}

static void dynamic_type_abort_deps_locked (struct ddsi_type *type, struct ddsrt_hh *visited)
{
  struct ddsi_domaingv *gv = type->gv;
  if (ddsi_type_visit_seen (visited, type))
    return;

  ddsi_type_ref_locked (gv, NULL, type);
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ALIAS:
      dynamic_type_abort_dep_locked (type->xt._u.alias.related_type, visited);
      break;
    case DDS_XTypes_TK_SEQUENCE:
      dynamic_type_abort_dep_locked (type->xt._u.seq.c.element_type, visited);
      break;
    case DDS_XTypes_TK_ARRAY:
      dynamic_type_abort_dep_locked (type->xt._u.array.c.element_type, visited);
      break;
    case DDS_XTypes_TK_MAP:
      dynamic_type_abort_dep_locked (type->xt._u.map.key_type, visited);
      dynamic_type_abort_dep_locked (type->xt._u.map.c.element_type, visited);
      break;
    case DDS_XTypes_TK_STRUCTURE:
      dynamic_type_abort_dep_locked (type->xt._u.structure.base_type, visited);
      for (uint32_t m = 0; m < type->xt._u.structure.members.length; m++)
        dynamic_type_abort_dep_locked (type->xt._u.structure.members.seq[m].type, visited);
      break;
    case DDS_XTypes_TK_UNION:
      dynamic_type_abort_dep_locked (type->xt._u.union_type.disc_type, visited);
      for (uint32_t m = 0; m < type->xt._u.union_type.members.length; m++)
        dynamic_type_abort_dep_locked (type->xt._u.union_type.members.seq[m].type, visited);
      break;
    default:
      break;
  }

  /* Unidentified construction nodes have no dependency table entries or SCC
     refcount consolidation. Finalize their owned XTypes payloads directly so
     their construction refs are dropped; the outer ddsi_type shells remain
     alive until their normal refs are released by the public dynamic type
     handles. */
  type->state = DDSI_TYPE_INVALID;
  ddsi_xt_type_fini_owned (gv, type, &type->xt, false);
  ddsi_type_unref_locked (gv, type);
}

static void dynamic_type_abort_unidentified_graph_locked (struct ddsi_type *type)
{
  struct ddsrt_hh *visited = ddsi_type_visit_new ();
  dynamic_type_abort_dep_locked (type, visited);
  ddsi_type_visit_free (visited);
}

dds_return_t ddsi_dynamic_type_abort (struct ddsi_type *type)
{
  struct ddsi_domaingv *gv = type->gv;
  ddsrt_mutex_lock (&gv->typelib_lock);
  dds_return_t ret = DDS_RETCODE_PRECONDITION_NOT_MET;
  if (ddsi_typeid_is_none (&type->xt.id) &&
      (type->state == DDSI_TYPE_CONSTRUCTING || type->state == DDSI_TYPE_COMPLETING || type->state == DDSI_TYPE_INVALID))
  {
    dynamic_type_abort_unidentified_graph_locked (type);
    ret = DDS_RETCODE_OK;
  }
  ddsrt_mutex_unlock (&gv->typelib_lock);
  return ret;
}

static dds_return_t dynamic_type_register_dep (struct ddsi_type *type, struct ddsi_type **dep_type)
{
  /* Dynamic construction hands dependency references to the containing type
     before the type identifiers and explicit dependency edges exist.  Register
     the edge, then drop the extra reference acquired by the dependency table so
     the field keeps owning the same reference it already had.  If the graph is
     recursive, SCC activation later converts those same-SCC field references
     into a single component refcount. */
  dds_return_t ret = ddsi_type_register_dep (type->gv, &type->xt.id, dep_type, &(*dep_type)->xt.id.x);
  if (ret == DDS_RETCODE_OK)
    ddsi_type_unref_locked (type->gv, *dep_type);
  return ret;
}

static dds_return_t dynamic_type_ref_deps (struct ddsi_type *type)
{
  dds_return_t ret = DDS_RETCODE_OK;
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ALIAS:
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.alias.related_type)) != DDS_RETCODE_OK)
        goto err;
      break;
    case DDS_XTypes_TK_SEQUENCE:
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.seq.c.element_type)) != DDS_RETCODE_OK)
        goto err;
      break;
    case DDS_XTypes_TK_ARRAY:
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.array.c.element_type)) != DDS_RETCODE_OK)
        goto err;
      break;
    case DDS_XTypes_TK_MAP:
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.map.c.element_type)) != DDS_RETCODE_OK)
        goto err;
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.map.key_type)) != DDS_RETCODE_OK)
        goto err;
      break;
    case DDS_XTypes_TK_STRUCTURE:
      if (type->xt._u.structure.base_type)
      {
        if ((ret = dynamic_type_register_dep (type, &type->xt._u.structure.base_type)) != DDS_RETCODE_OK)
          goto err;
      }
      for (uint32_t m = 0; m < type->xt._u.structure.members.length; m++)
      {
        if ((ret = dynamic_type_register_dep (type, &type->xt._u.structure.members.seq[m].type)) != DDS_RETCODE_OK)
          goto err;
      }
      break;
    case DDS_XTypes_TK_UNION:
      if ((ret = dynamic_type_register_dep (type, &type->xt._u.union_type.disc_type)) != DDS_RETCODE_OK)
        goto err;
      for (uint32_t m = 0; m < type->xt._u.union_type.members.length; m++)
      {
        if ((ret = dynamic_type_register_dep (type, &type->xt._u.union_type.members.seq[m].type)) != DDS_RETCODE_OK)
          goto err;
      }
      break;
    default:
      // other types don't have dependencies
      break;
  }
err:
  return ret;
}

static dds_return_t dynamic_type_complete_type_specific (struct ddsi_type *type)
{
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ENUM: {
      if (type->xt._u.enum_type.literals.length == 0)
        return DDS_RETCODE_BAD_PARAMETER;
      bool has_default = false;
      for (uint32_t l = 0; !has_default && l < type->xt._u.enum_type.literals.length; l++)
        has_default = type->xt._u.enum_type.literals.seq[l].flags & DDS_XTypes_IS_DEFAULT;
      if (!has_default)
        type->xt._u.enum_type.literals.seq[0].flags |= DDS_XTypes_IS_DEFAULT;
      break;
    }
    default:
      // no specific type completion required
      break;
  }
  return DDS_RETCODE_OK;
}

static dds_return_t dynamic_type_mark_completing_locked (struct ddsi_type **type)
{
  dds_return_t ret = DDS_RETCODE_OK;
  struct ddsi_domaingv *gv = (*type)->gv;
  ddsi_type_canonicalize_locked (gv, type);

  if ((*type)->state == DDSI_TYPE_INVALID)
    return DDS_RETCODE_BAD_PARAMETER;
  if ((*type)->state == DDSI_TYPE_COMPLETING)
    return ret;

  if ((*type)->state != DDSI_TYPE_CONSTRUCTING)
  {
    assert (ddsi_type_resolved_locked (gv, *type, DDSI_TYPE_IGNORE_DEPS));
    return ret;
  }

  /* Specific finalization for types */
  if ((ret = dynamic_type_complete_type_specific (*type)) != DDS_RETCODE_OK)
  {
    (*type)->state = DDSI_TYPE_INVALID;
    return ret;
  }

  (*type)->state = DDSI_TYPE_COMPLETING;
  if ((ret = dynamic_type_mark_deps_completing_locked (*type)) != DDS_RETCODE_OK)
    (*type)->state = DDSI_TYPE_INVALID;
  return ret;
}

static dds_return_t dynamic_type_track_replaced_locked (struct ddsi_domaingv *gv, struct dynamic_type_replaced_node **replaced, struct ddsi_type *type)
{
  struct dynamic_type_replaced_node *node = ddsrt_malloc (sizeof (*node));
  if (node == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  ddsi_type_ref_locked (gv, &node->type, type);
  node->next = *replaced;
  *replaced = node;
  return DDS_RETCODE_OK;
}

static void dynamic_type_free_replaced_locked (struct ddsi_domaingv *gv, struct dynamic_type_replaced_node *replaced, bool prune)
{
  while (replaced != NULL)
  {
    struct dynamic_type_replaced_node *node = replaced;
    replaced = node->next;
    if (prune && node->type->state == DDSI_TYPE_REPLACED)
      ddsi_xt_type_fini_owned (gv, node->type, &node->type->xt, false);
    ddsi_type_unref_locked (gv, node->type);
    ddsrt_free (node);
  }
}

static void dynamic_type_replace_locked (struct ddsi_type **type, struct ddsi_type *ref_type)
{
  struct ddsi_domaingv *gv = (*type)->gv;
  struct ddsi_type *old_type = *type;

  ddsi_type_ref_locked (gv, type, ref_type);
  ddsi_type_replace_locked (gv, old_type, ref_type);
  ddsi_type_unref_locked (gv, old_type);
}

static dds_return_t dynamic_type_finalize_locked (struct ddsi_type **type, struct dynamic_type_finalize_state *state)
{
  dds_return_t ret = DDS_RETCODE_OK;
  struct ddsi_domaingv *gv = (*type)->gv;
  ddsi_type_canonicalize_locked (gv, type);

  if ((*type)->state == DDSI_TYPE_INVALID)
    return DDS_RETCODE_BAD_PARAMETER;
  if ((*type)->state != DDSI_TYPE_COMPLETING)
  {
    assert (ddsi_type_resolved_locked (gv, *type, DDSI_TYPE_IGNORE_DEPS));
    return ret;
  }

  if (ddsi_type_visit_seen (state->visited, *type))
    return ret;

  struct DDS_XTypes_TypeIdentifier ti;
  ddsi_xt_get_typeid_impl (&(*type)->xt, &ti, (*type)->xt.kind);

  struct ddsi_type *ref_type = ddsi_type_lookup_locked_impl (gv, &ti);
  if (ref_type && ddsi_type_resolved_locked (gv, ref_type, DDSI_TYPE_IGNORE_DEPS))
  {
    /* A known definition can still depend on a missing TypeObject. Install
       the dependencies supplied by the new graph before discarding it. */
    if (ref_type->state == DDSI_TYPE_PARTIAL_RESOLVED &&
        (ret = dynamic_type_finalize_deps_locked (*type, state)) != DDS_RETCODE_OK)
      goto err_typeid;
    /* The constructed type exists in the type library and is resolved, so replace the type
       pointer with the existing type. Other dynamic type handles can still reference
       the constructed object, so it remains as a forwarding record until those refs
       are released or canonicalized. */
    if ((ret = dynamic_type_track_replaced_locked (gv, &state->replaced, *type)) != DDS_RETCODE_OK)
      goto err_typeid;
    dynamic_type_replace_locked (type, ref_type);
  }
  else if (ref_type && ref_type->state == DDSI_TYPE_INVALID)
  {
    (*type)->state = DDSI_TYPE_INVALID;
    ret = DDS_RETCODE_BAD_PARAMETER;
  }
  else
  {
    if (ref_type != NULL)
    {
      /* The constructed type exists in the type library, but is not (fully) resolved. */
      if ((ret = dynamic_type_track_replaced_locked (gv, &state->replaced, *type)) != DDS_RETCODE_OK)
        goto err_typeid;
      if (ddsi_xt_missing_definition (&ref_type->xt))
      {
        ddsi_typeid_fini (&ref_type->xt.id);
        ddsi_xt_copy (gv, &ref_type->xt, &(*type)->xt);
        /* ddsi_xt_copy also copies the construction record's current id,
           which may not yet be the canonical id computed above. */
        ddsi_typeid_fini (&ref_type->xt.id);
        ddsi_typeid_copy_impl (&ref_type->xt.id.x, &ti);
        ref_type->xt.kind = ddsi_typeid_kind (&ref_type->xt.id);
      }
      dynamic_type_replace_locked (type, ref_type);
      (void) ddsi_type_visit_seen (state->visited, *type);
    }

    if (ref_type == NULL)
    {
      ddsi_typeid_copy_impl (&(*type)->xt.id.x, &ti);
      (*type)->xt.kind = ddsi_typeid_kind (&(*type)->xt.id);
    }
    assert ((*type)->xt.kind != DDSI_TYPEID_KIND_INVALID); // internally generated, so must be valid

    if ((*type)->xt.id.x._d == DDS_XTypes_TI_STRONGLY_CONNECTED_COMPONENT && (*type)->scc == NULL)
      ret = ddsi_type_scc_attach_locked (gv, *type, &(*type)->xt.id.x._u.sc_component_id);
    if (ret == DDS_RETCODE_OK)
    {
      (*type)->state = DDSI_TYPE_COMPLETING;
      if (ref_type == NULL)
        ddsrt_avl_insert (&ddsi_typelib_treedef, &gv->typelib, *type);

      if ((ret = dynamic_type_finalize_deps_locked (*type, state)) != DDS_RETCODE_OK)
      {
        assert (ref_type == NULL); // if a valid type with same ID exists, the constructed type can't be invalid
        (*type)->state = DDSI_TYPE_INVALID;
      }
      else if ((ret = dynamic_type_ref_deps (*type)) != DDS_RETCODE_OK)
      {
        assert (ref_type == NULL); // if a valid type with same ID exists, the constructed type can't be invalid
        (*type)->state = DDSI_TYPE_INVALID;
      }
      else
      {
        (*type)->state = DDSI_TYPE_PARTIAL_RESOLVED;
        /* Registration checks the constructed graph before hashing and the
           state update validates its canonical definition before publishing.
           A scratch allocation failure leaves a complete definition available
           for retry. Finish installing its parents and their dependency edges. */
        ret = ddsi_type_update_state_locked (gv, *type);
        if (ret == DDS_RETCODE_OUT_OF_RESOURCES)
        {
          state->validation_deferred = true;
          ret = DDS_RETCODE_OK;
        }
      }
    }
    else
    {
      assert (ref_type == NULL); // if a valid type with same ID exists, the constructed type can't be invalid
      (*type)->state = DDSI_TYPE_INVALID;
    }
  }
err_typeid:
  ddsi_typeid_fini_impl (&ti);
  return ret;
}

static dds_return_t dynamic_type_complete_locked (struct ddsi_type **type)
{
  dds_return_t ret = DDS_RETCODE_OK;
  struct ddsi_domaingv *gv = (*type)->gv;
  ddsi_type_canonicalize_locked (gv, type);

  if ((*type)->state == DDSI_TYPE_INVALID)
    return DDS_RETCODE_BAD_PARAMETER;
  if ((*type)->state != DDSI_TYPE_CONSTRUCTING)
  {
    if ((*type)->state != DDSI_TYPE_COMPLETING)
      assert (ddsi_type_resolved_locked (gv, *type, DDSI_TYPE_IGNORE_DEPS));
    return ret;
  }

  /* Validate the completed definitions before assigning identifiers or creating
     dependency records. A rejected recursive graph can then be dismantled
     using construction references, without leaving an inactive SCC behind. */
  if ((ret = dynamic_type_mark_completing_locked (type)) != DDS_RETCODE_OK ||
      (ret = ddsi_xt_validate (gv, *type)) != DDS_RETCODE_OK)
  {
    /* A validation scratch allocation can also fail here. Aborting then
       invalidates even unidentified children held by another public handle;
       retrying after such a failure requires rebuilding those types. */
    dynamic_type_abort_unidentified_graph_locked (*type);
    return ret;
  }

  struct dynamic_type_finalize_state state = { .visited = ddsi_type_visit_new () };
  ret = dynamic_type_finalize_locked (type, &state);
  ddsi_type_visit_free (state.visited);
  dynamic_type_free_replaced_locked (gv, state.replaced, ret == DDS_RETCODE_OK);
  if (ret == DDS_RETCODE_OK && state.validation_deferred && (*type)->state != DDSI_TYPE_RESOLVED)
    ret = DDS_RETCODE_OUT_OF_RESOURCES;
  return ret;
}

static void dynamic_type_init (struct ddsi_domaingv *gv, struct ddsi_type *type, DDS_XTypes_TypeKind data_type, ddsi_typeid_kind_t kind)
{
  assert (type);
  type->gv = gv;
  type->refc = 1;
  type->state = DDSI_TYPE_CONSTRUCTING;
  type->xt._d = data_type;
  type->xt.kind = kind;
}

bool ddsi_dynamic_type_is_constructing (const struct ddsi_type *type)
{
  assert (type);
  return (type->state == DDSI_TYPE_CONSTRUCTING);
}

dds_return_t ddsi_dynamic_type_create_struct (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name, struct ddsi_type **base_type)
{
  dds_return_t ret = DDS_RETCODE_OK;
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
  {
    ret = DDS_RETCODE_OUT_OF_RESOURCES;
    goto err;
  }
  dynamic_type_init (gv, *type, DDS_XTypes_TK_STRUCTURE, DDSI_TYPEID_KIND_COMPLETE);
  if (*base_type)
    (*type)->xt._u.structure.base_type = *base_type;
  (*type)->xt._u.structure.flags = DDS_XTypes_IS_FINAL;
  (void) ddsrt_strlcpy ((*type)->xt._u.structure.detail.type_name, type_name, sizeof ((*type)->xt._u.structure.detail.type_name));
err:
  return ret;
}

dds_return_t ddsi_dynamic_type_create_union (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name, struct ddsi_type **discriminant_type)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_UNION, DDSI_TYPEID_KIND_COMPLETE);
  (*type)->xt._u.union_type.flags = DDS_XTypes_IS_FINAL;
  (*type)->xt._u.union_type.disc_type = *discriminant_type;
  (*type)->xt._u.union_type.disc_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD | DDS_XTypes_IS_MUST_UNDERSTAND;
  (void) ddsrt_strlcpy ((*type)->xt._u.union_type.detail.type_name, type_name, sizeof ((*type)->xt._u.union_type.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_sequence (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name, struct ddsi_type **element_type, uint32_t bound)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_SEQUENCE, DDSI_TYPEID_KIND_PLAIN_COLLECTION_COMPLETE);
  (*type)->xt._u.seq.bound = bound;
  (*type)->xt._u.seq.c.element_type = *element_type;
  (*type)->xt._u.seq.c.element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD; // default; callers can override before registration
  (void) ddsrt_strlcpy ((*type)->xt._u.seq.c.detail.type_name, type_name, sizeof ((*type)->xt._u.seq.c.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_array (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name, struct ddsi_type **element_type, uint32_t num_bounds, const uint32_t *bounds)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_ARRAY, DDSI_TYPEID_KIND_PLAIN_COLLECTION_COMPLETE);
  (*type)->xt._u.array.bounds._maximum = (*type)->xt._u.array.bounds._length = num_bounds;
  if (((*type)->xt._u.array.bounds._buffer = ddsrt_malloc (num_bounds * sizeof (*(*type)->xt._u.array.bounds._buffer))) == NULL)
  {
    ddsrt_free (*type);
    return DDS_RETCODE_OUT_OF_RESOURCES;
  }
  memcpy ((*type)->xt._u.array.bounds._buffer, bounds, num_bounds * sizeof (*(*type)->xt._u.array.bounds._buffer));
  (*type)->xt._u.array.c.element_type = *element_type;
  (*type)->xt._u.array.c.element_flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD; // default try-construct for array elements
  (void) ddsrt_strlcpy ((*type)->xt._u.array.c.detail.type_name, type_name, sizeof ((*type)->xt._u.array.c.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_enum (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_ENUM, DDSI_TYPEID_KIND_COMPLETE);
  (*type)->xt._u.enum_type.flags = DDS_XTypes_IS_FINAL;
  (*type)->xt._u.enum_type.bit_bound = 32;
  (void) ddsrt_strlcpy ((*type)->xt._u.enum_type.detail.type_name, type_name, sizeof ((*type)->xt._u.enum_type.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_bitmask (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_BITMASK, DDSI_TYPEID_KIND_COMPLETE);
  (*type)->xt._u.bitmask.flags = DDS_XTypes_IS_FINAL;
  (*type)->xt._u.bitmask.bit_bound = 32;
  (void) ddsrt_strlcpy ((*type)->xt._u.bitmask.detail.type_name, type_name, sizeof ((*type)->xt._u.bitmask.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_alias (struct ddsi_domaingv *gv, struct ddsi_type **type, const char *type_name, struct ddsi_type **aliased_type)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_ALIAS, DDSI_TYPEID_KIND_COMPLETE);
  (*type)->xt._u.alias.related_type = *aliased_type;
  (void) ddsrt_strlcpy ((*type)->xt._u.alias.detail.type_name, type_name, sizeof ((*type)->xt._u.alias.detail.type_name));
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_string8 (struct ddsi_domaingv *gv, struct ddsi_type **type, uint32_t bound)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_STRING8, DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE);
  (*type)->xt._u.str8.bound = bound;
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_string16 (struct ddsi_domaingv *gv, struct ddsi_type **type, uint32_t bound)
{
  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, DDS_XTypes_TK_STRING16, DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE);
  (*type)->xt._u.str16.bound = bound;
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_create_primitive (struct ddsi_domaingv *gv, struct ddsi_type **type, dds_dynamic_type_kind_t kind)
{
  uint8_t data_type = DDS_XTypes_TK_NONE;
  switch (kind)
  {
    case DDS_DYNAMIC_BOOLEAN: data_type = DDS_XTypes_TK_BOOLEAN; break;
    case DDS_DYNAMIC_BYTE: data_type = DDS_XTypes_TK_BYTE; break;
    case DDS_DYNAMIC_INT16: data_type = DDS_XTypes_TK_INT16; break;
    case DDS_DYNAMIC_INT32: data_type = DDS_XTypes_TK_INT32; break;
    case DDS_DYNAMIC_INT64: data_type = DDS_XTypes_TK_INT64; break;
    case DDS_DYNAMIC_UINT16: data_type = DDS_XTypes_TK_UINT16; break;
    case DDS_DYNAMIC_UINT32: data_type = DDS_XTypes_TK_UINT32; break;
    case DDS_DYNAMIC_UINT64: data_type = DDS_XTypes_TK_UINT64; break;
    case DDS_DYNAMIC_FLOAT32: data_type = DDS_XTypes_TK_FLOAT32; break;
    case DDS_DYNAMIC_FLOAT64: data_type = DDS_XTypes_TK_FLOAT64; break;
    case DDS_DYNAMIC_FLOAT128: data_type = DDS_XTypes_TK_FLOAT128; break;
    case DDS_DYNAMIC_INT8: data_type = DDS_XTypes_TK_INT8; break;
    case DDS_DYNAMIC_UINT8: data_type = DDS_XTypes_TK_UINT8; break;
    case DDS_DYNAMIC_CHAR8: data_type = DDS_XTypes_TK_CHAR8; break;
    case DDS_DYNAMIC_CHAR16: data_type = DDS_XTypes_TK_CHAR16; break;
    default:
      return DDS_RETCODE_BAD_PARAMETER;
  }

  if ((*type = ddsrt_calloc (1, sizeof (**type))) == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dynamic_type_init (gv, *type, data_type, DDSI_TYPEID_KIND_FULLY_DESCRIPTIVE);
  return DDS_RETCODE_OK;
}

static dds_return_t set_type_flags (struct ddsi_type *type, uint16_t flag, uint16_t mask)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  dds_return_t ret = DDS_RETCODE_OK;
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ENUM:
      if (type->xt._u.enum_type.literals.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
        type->xt._u.enum_type.flags = (type->xt._u.enum_type.flags & (uint16_t) ~mask) | flag;
      break;
    case DDS_XTypes_TK_BITMASK:
      if (type->xt._u.bitmask.bitflags.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
        type->xt._u.bitmask.flags = (type->xt._u.bitmask.flags & (uint16_t) ~mask) | flag;
      break;
    case DDS_XTypes_TK_STRUCTURE:
      if (type->xt._u.structure.members.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
        type->xt._u.structure.flags = (type->xt._u.structure.flags & (uint16_t) ~mask) | flag;
      break;
    case DDS_XTypes_TK_UNION:
      if (type->xt._u.union_type.members.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
        type->xt._u.union_type.flags = (type->xt._u.union_type.flags & (uint16_t) ~mask) | flag;
      break;
    default:
      abort ();
  }
  return ret;
}

dds_return_t ddsi_dynamic_type_set_extensibility (struct ddsi_type *type, enum dds_dynamic_type_extensibility extensibility)
{
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE
      || type->xt._d == DDS_XTypes_TK_UNION
      || type->xt._d == DDS_XTypes_TK_ENUM
      || type->xt._d == DDS_XTypes_TK_BITMASK);
  uint16_t flag = 0;
  if (extensibility == DDS_DYNAMIC_TYPE_EXT_FINAL)
    flag = DDS_XTypes_IS_FINAL;
  else if (extensibility == DDS_DYNAMIC_TYPE_EXT_APPENDABLE)
    flag = DDS_XTypes_IS_APPENDABLE;
  else if (extensibility == DDS_DYNAMIC_TYPE_EXT_MUTABLE)
    flag = DDS_XTypes_IS_MUTABLE;
  else
    abort ();
  return set_type_flags (type, flag, DDS_DYNAMIC_TYPE_EXT_FINAL | DDS_DYNAMIC_TYPE_EXT_APPENDABLE | DDS_DYNAMIC_TYPE_EXT_MUTABLE);
}

dds_return_t ddsi_dynamic_type_set_nested (struct ddsi_type *type, bool is_nested)
{
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE || type->xt._d == DDS_XTypes_TK_UNION);
  uint16_t flag = is_nested ? DDS_XTypes_IS_NESTED : 0u;
  return set_type_flags (type, flag, DDS_XTypes_IS_NESTED);
}

dds_return_t ddsi_dynamic_type_set_autoid (struct ddsi_type *type, enum dds_dynamic_type_autoid value)
{
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE || type->xt._d == DDS_XTypes_TK_UNION);
  assert (value == DDS_DYNAMIC_TYPE_AUTOID_HASH || value == DDS_DYNAMIC_TYPE_AUTOID_SEQUENTIAL);
  uint16_t flag = value == DDS_DYNAMIC_TYPE_AUTOID_HASH ? DDS_XTypes_IS_AUTOID_HASH : 0u;
  return set_type_flags (type, flag, DDS_XTypes_IS_AUTOID_HASH);
}

dds_return_t ddsi_dynamic_type_set_bitbound (struct ddsi_type *type, uint16_t bit_bound)
{
  assert (type->xt._d == DDS_XTypes_TK_ENUM || type->xt._d == DDS_XTypes_TK_BITMASK);
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  dds_return_t ret = DDS_RETCODE_OK;
  switch (type->xt._d)
  {
    case DDS_XTypes_TK_ENUM:
      if (type->xt._u.enum_type.literals.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
      {
        assert (bit_bound > 0 && bit_bound <= 32);
        type->xt._u.enum_type.bit_bound = bit_bound;
      }
      break;
    case DDS_XTypes_TK_BITMASK:
      if (type->xt._u.bitmask.bitflags.length > 0)
        ret = DDS_RETCODE_PRECONDITION_NOT_MET;
      else
      {
        assert (bit_bound > 0 && bit_bound <= 64);
        type->xt._u.bitmask.bit_bound = bit_bound;
      }
      break;
    default:
      abort ();
  }
  return ret;
}

uint32_t ddsi_dynamic_type_member_hashid (const char *name)
{
  uint32_t id;
  ddsrt_md5_state_t md5st;
  ddsrt_md5_byte_t digest[16];

  ddsrt_md5_init (&md5st);
  ddsrt_md5_append (&md5st, (ddsrt_md5_byte_t *) name, (unsigned int) strlen(name));
  ddsrt_md5_finish (&md5st, digest);
  id = digest[0] | ((uint32_t) digest[1] << 8) | ((uint32_t) digest[2] << 16) | ((uint32_t) digest[3] << 24);
  return id & DDSI_DYNAMIC_TYPE_MEMBERID_MASK;
}

static uint32_t next_struct_member_id (const struct ddsi_type *type, uint32_t index, bool declaration_order)
{
  uint32_t next = 0;
  while (type)
  {
    if (type->state == DDSI_TYPE_REPLACED)
      type = type->replacement;
    else if (type->xt._d == DDS_XTypes_TK_ALIAS)
      type = type->xt._u.alias.related_type;
    else if (type->xt._d == DDS_XTypes_TK_STRUCTURE)
    {
      const struct xt_struct_member_seq *members = &type->xt._u.structure.members;
      if (declaration_order)
      {
        if (index > members->length)
          index = members->length;
        if (index > 0)
          return (members->seq[index - 1].id + 1) & DDSI_DYNAMIC_TYPE_MEMBERID_MASK;
        index = DDS_DYNAMIC_MEMBER_INDEX_END;
      }
      else
      {
        for (uint32_t n = 0; n < members->length; n++)
          if (members->seq[n].id >= next)
            next = members->seq[n].id + 1;
      }
      type = type->xt._u.structure.base_type;
    }
    else
      return DDS_DYNAMIC_MEMBER_ID_INVALID;
  }
  return next;
}

dds_return_t ddsi_dynamic_type_add_struct_member (struct ddsi_type *type, struct ddsi_type **member_type, struct ddsi_dynamic_type_struct_member_param params)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE);
  if (type->xt._u.structure.members.length == UINT32_MAX)
    return DDS_RETCODE_BAD_PARAMETER;

  uint32_t member_id = params.id;
  if (member_id == DDS_DYNAMIC_MEMBER_ID_AUTO || member_id == DDS_DYNAMIC_MEMBER_ID_SEQUENTIAL)
  {
    if (type->xt._u.structure.flags & DDS_XTypes_IS_AUTOID_HASH)
      member_id = ddsi_dynamic_type_member_hashid (params.name);
    else
    {
      /* Registration of another dynamic type can canonicalize a shared base. */
      ddsrt_mutex_lock (&type->gv->typelib_lock);
      member_id = next_struct_member_id (type, params.index, params.id == DDS_DYNAMIC_MEMBER_ID_SEQUENTIAL);
      ddsrt_mutex_unlock (&type->gv->typelib_lock);
    }
  }
  /* The four most significant bits are reserved for the EMHEADER. */
  if (member_id & ~DDSI_DYNAMIC_TYPE_MEMBERID_MASK)
    return DDS_RETCODE_BAD_PARAMETER;

  for (uint32_t n = 0; n < type->xt._u.structure.members.length; n++)
    if (type->xt._u.structure.members.seq[n].id == member_id)
      return DDS_RETCODE_BAD_PARAMETER;

  struct xt_struct_member *tmp = ddsrt_realloc (type->xt._u.structure.members.seq,
      (type->xt._u.structure.members.length + 1) * sizeof (*type->xt._u.structure.members.seq));
  if (tmp == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  type->xt._u.structure.members.length++;
  type->xt._u.structure.members.seq = tmp;

  /* Set max index and move current members if required */
  uint32_t member_index = params.index;
  if (member_index > type->xt._u.structure.members.length - 1)
    member_index = type->xt._u.structure.members.length - 1;
  if (member_index < type->xt._u.structure.members.length - 1)
  {
    memmove (&type->xt._u.structure.members.seq[member_index + 1], &type->xt._u.structure.members.seq[member_index],
        (type->xt._u.structure.members.length - 1 - member_index) * sizeof (*type->xt._u.structure.members.seq));
  }

  struct xt_struct_member *m = &type->xt._u.structure.members.seq[member_index];
  memset (m, 0, sizeof (*m));
  m->type = *member_type;
  m->id = member_id;
  m->flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD;
  if (params.is_key)
    m->flags |= DDS_XTypes_IS_KEY;
  (void) ddsrt_strlcpy (m->detail.name, params.name, sizeof (m->detail.name));
  ddsi_xt_get_namehash (m->detail.name_hash, m->detail.name);
  return DDS_RETCODE_OK;
}

static int dynamic_type_union_label_cmp (const void *va, const void *vb)
{
  const int32_t a = *((const int32_t *) va);
  const int32_t b = *((const int32_t *) vb);
  return (a > b) - (a < b);
}

static dds_return_t dynamic_type_init_union_labels (struct DDS_XTypes_UnionCaseLabelSeq *dst, uint32_t n_labels, const int32_t *labels)
{
  memset (dst, 0, sizeof (*dst));
  if (n_labels == 0)
    return DDS_RETCODE_OK;

  assert (labels != NULL);
  assert (sizeof (*dst->_buffer) == sizeof (*labels));
  dst->_buffer = ddsrt_malloc (n_labels * sizeof (*dst->_buffer));
  if (dst->_buffer == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  dst->_maximum = dst->_length = n_labels;
  dst->_release = true;
  memcpy (dst->_buffer, labels, n_labels * sizeof (*dst->_buffer));
  qsort (dst->_buffer, n_labels, sizeof (*dst->_buffer), dynamic_type_union_label_cmp);
  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_add_union_member (struct ddsi_type *type, struct ddsi_type **member_type, struct ddsi_dynamic_type_union_member_param params)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->gv == (*member_type)->gv);
  assert (type->xt._d == DDS_XTypes_TK_UNION);
  dds_return_t ret;

  // check member id or set to max+1
  uint32_t member_id = 1;
  if (params.id == DDS_DYNAMIC_MEMBER_ID_INVALID)
  {
    if (type->xt._u.union_type.flags & DDS_XTypes_IS_AUTOID_HASH)
      member_id = ddsi_dynamic_type_member_hashid (params.name);
    else
    {
      for (uint32_t n = 0; n < type->xt._u.union_type.members.length; n++)
        if (type->xt._u.union_type.members.seq[n].id >= member_id)
          member_id = type->xt._u.union_type.members.seq[n].id + 1;
    }
  }
  else
  {
    // The 4 most significant bits in the member id are reserved (used in EMHEADER)
    if (params.id & ~DDSI_DYNAMIC_TYPE_MEMBERID_MASK)
      return DDS_RETCODE_BAD_PARAMETER;
    member_id = params.id;
  }
  if ((type->xt._u.union_type.flags & DDS_XTypes_IS_MUTABLE) && member_id == 0)
    return DDS_RETCODE_BAD_PARAMETER;
  if (params.n_labels > 0 && params.labels == NULL)
    return DDS_RETCODE_BAD_PARAMETER;
  for (uint32_t lp = 0; lp < params.n_labels; lp++)
  {
    for (uint32_t lq = lp + 1; lq < params.n_labels; lq++)
    {
      if (params.labels[lp] == params.labels[lq])
        return DDS_RETCODE_BAD_PARAMETER;
    }
  }

  // Detect duplicate labels, duplicate member ids and multiple default members
  for (uint32_t n = 0; n < type->xt._u.union_type.members.length; n++)
  {
    if (type->xt._u.union_type.members.seq[n].id == member_id)
      return DDS_RETCODE_BAD_PARAMETER;
    if (params.is_default && (type->xt._u.union_type.members.seq[n].flags & DDS_XTypes_IS_DEFAULT))
      return DDS_RETCODE_BAD_PARAMETER;
    for (uint32_t lp = 0; lp < params.n_labels; lp++)
    {
      for (uint32_t lm = 0; lm < type->xt._u.union_type.members.seq[n].label_seq._length; lm++)
      {
        if (type->xt._u.union_type.members.seq[n].label_seq._buffer[lm] == params.labels[lp])
          return DDS_RETCODE_BAD_PARAMETER;
      }
    }
  }

  struct DDS_XTypes_UnionCaseLabelSeq label_seq;
  if ((ret = dynamic_type_init_union_labels (&label_seq, params.n_labels, params.labels)) != DDS_RETCODE_OK)
    return ret;

  const uint32_t length = type->xt._u.union_type.members.length;
  struct xt_union_member *tmp = ddsrt_realloc (type->xt._u.union_type.members.seq,
      (length + 1) * sizeof (*type->xt._u.union_type.members.seq));
  if (tmp == NULL)
  {
    ddsrt_free (label_seq._buffer);
    return DDS_RETCODE_OUT_OF_RESOURCES;
  }
  type->xt._u.union_type.members.seq = tmp;
  type->xt._u.union_type.members.length = length + 1;

  /* Set max index and move current members if required */
  uint32_t member_index = params.index;
  if (member_index > length)
    member_index = length;
  if (member_index < length)
  {
    memmove (&type->xt._u.union_type.members.seq[member_index + 1], &type->xt._u.union_type.members.seq[member_index],
        (length - member_index) * sizeof (*type->xt._u.union_type.members.seq));
  }

  struct xt_union_member *m = &type->xt._u.union_type.members.seq[member_index];
  memset (m, 0, sizeof (*m));
  m->type = *member_type;
  m->id = member_id;
  (void) ddsrt_strlcpy (m->detail.name, params.name, sizeof (m->detail.name));
  ddsi_xt_get_namehash (m->detail.name_hash, m->detail.name);
  m->flags = DDS_XTypes_TRY_CONSTRUCT_DISCARD;
  if (params.is_default)
    m->flags |= DDS_XTypes_IS_DEFAULT;
  m->label_seq = label_seq;
  return DDS_RETCODE_OK;
}

static int32_t dynamic_type_enum_value_min (uint16_t bit_bound)
{
  return (bit_bound >= 32) ? INT32_MIN : -(int32_t) (UINT32_C (1) << (bit_bound - 1));
}

static int32_t dynamic_type_enum_value_max (uint16_t bit_bound)
{
  return (bit_bound >= 32) ? INT32_MAX : (int32_t) ((UINT32_C (1) << (bit_bound - 1)) - 1);
}

dds_return_t ddsi_dynamic_type_add_enum_literal (struct ddsi_type *type, struct ddsi_dynamic_type_enum_literal_param params)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_ENUM);

  /* Dynamic enum literals are semantic signed Int32 values. Range checks use
     @bit_bound; cdrstream image conversion happens later in typebuilder. */
  assert (type->xt._u.enum_type.bit_bound <= 32);
  const int32_t min_literal_value = dynamic_type_enum_value_min (type->xt._u.enum_type.bit_bound);
  const int32_t max_literal_value = dynamic_type_enum_value_max (type->xt._u.enum_type.bit_bound);

  if (type->xt._u.enum_type.literals.length == UINT32_MAX)
    return DDS_RETCODE_BAD_PARAMETER;

  int32_t literal_value = 0;
  if (params.is_auto_value)
  {
    if (type->xt._u.enum_type.literals.length > 0)
    {
      int32_t max_value = type->xt._u.enum_type.literals.seq[0].value;
      for (uint32_t n = 1; n < type->xt._u.enum_type.literals.length; n++)
      {
        if (type->xt._u.enum_type.literals.seq[n].value > max_value)
          max_value = type->xt._u.enum_type.literals.seq[n].value;
      }
      if (max_value == max_literal_value)
        return DDS_RETCODE_BAD_PARAMETER;
      literal_value = max_value + 1;
    }
  }
  else
  {
    if (params.value < min_literal_value || params.value > max_literal_value)
      return DDS_RETCODE_BAD_PARAMETER;
    for (uint32_t n = 0; n < type->xt._u.enum_type.literals.length; n++)
      if (type->xt._u.enum_type.literals.seq[n].value == params.value)
        return DDS_RETCODE_BAD_PARAMETER;
    literal_value = params.value;
  }

  for (uint32_t n = 0; n < type->xt._u.enum_type.literals.length; n++)
  {
    if (params.is_default && (type->xt._u.enum_type.literals.seq[n].flags & DDS_XTypes_IS_DEFAULT))
      return DDS_RETCODE_BAD_PARAMETER;
    if (!strcmp (type->xt._u.enum_type.literals.seq[n].detail.name, params.name))
      return DDS_RETCODE_BAD_PARAMETER;
  }

  struct xt_enum_literal *tmp = ddsrt_realloc (type->xt._u.enum_type.literals.seq,
      (type->xt._u.enum_type.literals.length + 1) * sizeof (*type->xt._u.enum_type.literals.seq));
  if (tmp == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  type->xt._u.enum_type.literals.length++;
  type->xt._u.enum_type.literals.seq = tmp;

  struct xt_enum_literal *l = &type->xt._u.enum_type.literals.seq[type->xt._u.enum_type.literals.length - 1];
  memset (l, 0, sizeof (*l));
  l->value = literal_value;
  if (params.is_default)
    l->flags |= DDS_XTypes_IS_DEFAULT;
  (void) ddsrt_strlcpy (l->detail.name, params.name, sizeof (l->detail.name));
  ddsi_xt_get_namehash (l->detail.name_hash, l->detail.name);

  return DDS_RETCODE_OK;
}

dds_return_t ddsi_dynamic_type_add_bitmask_field (struct ddsi_type *type, struct ddsi_dynamic_type_bitmask_field_param params)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_BITMASK);
  if (type->xt._u.bitmask.bitflags.length == type->xt._u.bitmask.bit_bound)
    return DDS_RETCODE_BAD_PARAMETER;

  uint16_t position = 0;
  if (params.is_auto_position)
  {
    for (uint32_t n = 0; n < type->xt._u.bitmask.bitflags.length; n++)
    {
      if (type->xt._u.bitmask.bitflags.seq[n].position >= position)
      {
        if (type->xt._u.bitmask.bitflags.seq[n].position == type->xt._u.bitmask.bit_bound - 1)
          return DDS_RETCODE_BAD_PARAMETER;
        position = (uint16_t) (type->xt._u.bitmask.bitflags.seq[n].position + 1);
      }
    }
  }
  else
  {
    if (params.position >= type->xt._u.bitmask.bit_bound)
      return DDS_RETCODE_BAD_PARAMETER;
    for (uint32_t n = 0; n < type->xt._u.bitmask.bitflags.length; n++)
      if (type->xt._u.bitmask.bitflags.seq[n].position == params.position)
        return DDS_RETCODE_BAD_PARAMETER;
    position = params.position;
  }

  struct xt_bitflag *tmp = ddsrt_realloc (type->xt._u.bitmask.bitflags.seq,
      (type->xt._u.bitmask.bitflags.length + 1) * sizeof (*type->xt._u.bitmask.bitflags.seq));
  if (tmp == NULL)
    return DDS_RETCODE_OUT_OF_RESOURCES;
  type->xt._u.bitmask.bitflags.length++;
  type->xt._u.bitmask.bitflags.seq = tmp;

  struct xt_bitflag *f = &type->xt._u.bitmask.bitflags.seq[type->xt._u.bitmask.bitflags.length - 1];
  memset (f, 0, sizeof (*f));
  f->position = position;
  (void) ddsrt_strlcpy (f->detail.name, params.name, sizeof (f->detail.name));
  ddsi_xt_get_namehash (f->detail.name_hash, f->detail.name);

  return DDS_RETCODE_OK;
}

static dds_return_t find_struct_member (struct ddsi_type *type, uint32_t member_id, uint32_t *member_index)
{
  if (member_id == DDS_DYNAMIC_MEMBER_ID_AUTO)
  {
    if (type->xt._u.structure.members.length == 0)
      return DDS_RETCODE_BAD_PARAMETER;
    *member_index = type->xt._u.structure.members.length - 1;
    return DDS_RETCODE_OK;
  }
  else
  {
    for (uint32_t n = 0; n < type->xt._u.structure.members.length; n++)
    {
      if (type->xt._u.structure.members.seq[n].id == member_id)
      {
        *member_index = n;
        return DDS_RETCODE_OK;
      }
    }
    return DDS_RETCODE_BAD_PARAMETER;
  }
}

enum dynamic_union_member_selection {
  DYNAMIC_UNION_MEMBER_CASE,
  DYNAMIC_UNION_MEMBER_DISCRIMINATOR
};

static dds_return_t find_union_member (struct ddsi_type *type, uint32_t member_id, enum dynamic_union_member_selection *selection, uint32_t *member_index)
{
  if (member_id == DDS_DYNAMIC_MEMBER_ID_DISCRIMINATOR)
  {
    *selection = DYNAMIC_UNION_MEMBER_DISCRIMINATOR;
    return DDS_RETCODE_OK;
  }
  else if (member_id == DDS_DYNAMIC_MEMBER_ID_AUTO)
  {
    if (type->xt._u.union_type.members.length == 0)
      return DDS_RETCODE_BAD_PARAMETER;
    *selection = DYNAMIC_UNION_MEMBER_CASE;
    *member_index = type->xt._u.union_type.members.length - 1;
    return DDS_RETCODE_OK;
  }
  else
  {
    for (uint32_t n = 0; n < type->xt._u.union_type.members.length; n++)
    {
      if (type->xt._u.union_type.members.seq[n].id == member_id)
      {
        *selection = DYNAMIC_UNION_MEMBER_CASE;
        *member_index = n;
        return DDS_RETCODE_OK;
      }
    }
    if (member_id == 0)
    {
      *selection = DYNAMIC_UNION_MEMBER_DISCRIMINATOR;
      return DDS_RETCODE_OK;
    }
    return DDS_RETCODE_BAD_PARAMETER;
  }
}

static dds_return_t set_struct_member_flag (struct ddsi_type *type, uint32_t member_id, bool set, uint16_t flag)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE);
  dds_return_t ret;
  uint32_t member_index = 0;
  if ((ret = find_struct_member (type, member_id, &member_index)) == DDS_RETCODE_OK)
  {
    if (set)
      type->xt._u.structure.members.seq[member_index].flags |= flag;
    else
      type->xt._u.structure.members.seq[member_index].flags &= (uint16_t) ~flag;
  }
  return ret;
}

static dds_return_t set_union_member_flag (struct ddsi_type *type, uint32_t member_id, bool set, uint16_t flag, bool allow_case, bool allow_disc)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_UNION);
  dds_return_t ret;
  enum dynamic_union_member_selection selection;
  uint32_t member_index;
  if ((ret = find_union_member (type, member_id, &selection, &member_index)) == DDS_RETCODE_OK)
  {
    if ((selection == DYNAMIC_UNION_MEMBER_CASE && !allow_case) ||
        (selection == DYNAMIC_UNION_MEMBER_DISCRIMINATOR && !allow_disc))
      return DDS_RETCODE_BAD_PARAMETER;
    DDS_XTypes_MemberFlag * const flags = (selection == DYNAMIC_UNION_MEMBER_DISCRIMINATOR) ? &type->xt._u.union_type.disc_flags : &type->xt._u.union_type.members.seq[member_index].flags;
    if (set)
      *flags |= flag;
    else
      *flags &= (uint16_t) ~flag;
  }
  return ret;
}

dds_return_t ddsi_dynamic_type_member_set_key (struct ddsi_type *type, uint32_t member_id, bool is_key)
{
  return set_struct_member_flag (type, member_id, is_key, DDS_XTypes_IS_KEY);
}

dds_return_t ddsi_dynamic_type_member_set_optional (struct ddsi_type *type, uint32_t member_id, bool is_optional)
{
  return set_struct_member_flag (type, member_id, is_optional, DDS_XTypes_IS_OPTIONAL);
}

dds_return_t ddsi_dynamic_struct_member_set_external (struct ddsi_type *type, uint32_t member_id, bool is_external)
{
  return set_struct_member_flag (type, member_id, is_external, DDS_XTypes_IS_EXTERNAL);
}

dds_return_t ddsi_dynamic_union_member_set_external (struct ddsi_type *type, uint32_t member_id, bool is_external)
{
  return set_union_member_flag (type, member_id, is_external, DDS_XTypes_IS_EXTERNAL, true, false);
}

dds_return_t ddsi_dynamic_union_member_set_key (struct ddsi_type *type, uint32_t member_id, bool is_key)
{
  return set_union_member_flag (type, member_id, is_key, DDS_XTypes_IS_KEY, false, true);
}

dds_return_t ddsi_dynamic_type_member_set_must_understand (struct ddsi_type *type, uint32_t member_id, bool is_must_understand)
{
  return set_struct_member_flag (type, member_id, is_must_understand, DDS_XTypes_IS_MUST_UNDERSTAND);
}

dds_return_t ddsi_dynamic_type_member_set_hashid (struct ddsi_type *type, uint32_t member_id, const char *hash_member_name)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE || type->xt._d == DDS_XTypes_TK_UNION);
  dds_return_t ret;
  uint32_t member_index;
  uint32_t id = ddsi_dynamic_type_member_hashid (hash_member_name);
  if (type->xt._d == DDS_XTypes_TK_STRUCTURE)
  {
    if (!(type->xt._u.structure.flags & DDS_XTypes_IS_AUTOID_HASH))
      return DDS_RETCODE_PRECONDITION_NOT_MET;
    if ((ret = find_struct_member (type, member_id, &member_index)) == DDS_RETCODE_OK)
    {
      for (uint32_t n = 0; n < type->xt._u.structure.members.length; n++)
        if (type->xt._u.structure.members.seq[n].id == id)
          return DDS_RETCODE_BAD_PARAMETER;

      type->xt._u.structure.members.seq[member_index].id = id;
    }
  }
  else
  {
    if (!(type->xt._u.union_type.flags & DDS_XTypes_IS_AUTOID_HASH))
      return DDS_RETCODE_PRECONDITION_NOT_MET;
    enum dynamic_union_member_selection selection;
    if ((ret = find_union_member (type, member_id, &selection, &member_index)) == DDS_RETCODE_OK)
    {
      if (selection != DYNAMIC_UNION_MEMBER_CASE)
        return DDS_RETCODE_BAD_PARAMETER;
      if ((type->xt._u.union_type.flags & DDS_XTypes_IS_MUTABLE) && id == 0)
        return DDS_RETCODE_BAD_PARAMETER;
      for (uint32_t n = 0; n < type->xt._u.union_type.members.length; n++)
        if (type->xt._u.union_type.members.seq[n].id == id)
          return DDS_RETCODE_BAD_PARAMETER;
      type->xt._u.union_type.members.seq[member_index].id = id;
    }
  }
  return ret;
}

static void set_try_construct (uint16_t * const flags, enum dds_dynamic_type_try_construct try_construct)
{
  const uint16_t tc_mask = (uint16_t)(DDS_XTypes_TRY_CONSTRUCT1 | DDS_XTypes_TRY_CONSTRUCT2);
  uint16_t tc_set = 0;
  switch (try_construct)
  {
    case DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_DISCARD:
      tc_set = DDS_XTypes_TRY_CONSTRUCT_DISCARD;
      break;
    case DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_USE_DEFAULT:
      tc_set = DDS_XTypes_TRY_CONSTRUCT_USE_DEFAULT;
      break;
    case DDS_DYNAMIC_MEMBER_TRY_CONSTRUCT_TRIM:
      tc_set = DDS_XTypes_TRY_CONSTRUCT_TRIM;
      break;
  }
  *flags = (uint16_t) ((*flags & ~tc_mask) | tc_set);
}

dds_return_t ddsi_dynamic_type_member_set_try_construct (struct ddsi_type *type, uint32_t member_id, enum dds_dynamic_type_try_construct try_construct)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_STRUCTURE || type->xt._d == DDS_XTypes_TK_UNION);
  dds_return_t ret;
  uint32_t member_index;
  if (type->xt._d == DDS_XTypes_TK_STRUCTURE)
  {
    if ((ret = find_struct_member (type, member_id, &member_index)) == DDS_RETCODE_OK)
      set_try_construct (&type->xt._u.structure.members.seq[member_index].flags, try_construct);
  }
  else
  {
    enum dynamic_union_member_selection selection;
    if ((ret = find_union_member (type, member_id, &selection, &member_index)) == DDS_RETCODE_OK)
    {
      uint16_t * const flags = (selection == DYNAMIC_UNION_MEMBER_DISCRIMINATOR)
        ? &type->xt._u.union_type.disc_flags
        : &type->xt._u.union_type.members.seq[member_index].flags;
      set_try_construct (flags, try_construct);
    }
  }
  return ret;
}

dds_return_t ddsi_dynamic_type_set_try_construct (struct ddsi_type *type, enum dds_dynamic_type_try_construct try_construct)
{
  assert (type->state == DDSI_TYPE_CONSTRUCTING);
  assert (type->xt._d == DDS_XTypes_TK_SEQUENCE);
  set_try_construct (&type->xt._u.seq.c.element_flags, try_construct);
  return DDS_RETCODE_OK;
}

/* A previously installed graph can still be awaiting validation. Registration
   publishes TypeInformation only after both representations have resolved. */
static dds_return_t dynamic_type_require_resolved_locked (struct ddsi_domaingv *gv, struct ddsi_type *type,
    struct ddsi_type_match_updates *matches)
{
  if (type->state == DDSI_TYPE_PARTIAL_RESOLVED)
  {
    dds_return_t ret = ddsi_type_retry_validation_locked (gv, type, &matches->endpoints, &matches->count);
    if (ret != DDS_RETCODE_OK)
      return ret;
  }
  return type->state == DDSI_TYPE_RESOLVED ? DDS_RETCODE_OK : DDS_RETCODE_PRECONDITION_NOT_MET;
}

static int compare_proxy_endpoints (const void *va, const void *vb)
{
  struct ddsi_generic_proxy_endpoint * const *a = va;
  struct ddsi_generic_proxy_endpoint * const *b = vb;
  return ddsi_compare_guid (&(*a)->e.guid, &(*b)->e.guid);
}

dds_return_t ddsi_dynamic_type_register (struct ddsi_type **type_c, struct ddsi_type **type_m, ddsi_typeinfo_t **type_info)
{
  dds_return_t ret;
  struct ddsi_domaingv *gv = (*type_c)->gv;
  struct ddsi_type_match_updates matches = { 0 };
  struct ddsi_thread_state *thrst = ddsi_lookup_thread_state ();
  ddsi_thread_state_awake (thrst, gv);
  ddsrt_mutex_lock (&gv->typelib_lock);
  /* Both completion and minimal TypeObject generation can resolve existing
     proxy types, including a different parent that shares a dependency. */
  assert (gv->typelib_match_updates == NULL);
  gv->typelib_match_updates = &matches;
  if ((ret = dynamic_type_complete_locked (type_c)) != DDS_RETCODE_OK ||
      (ret = dynamic_type_require_resolved_locked (gv, *type_c, &matches)) != DDS_RETCODE_OK)
    goto err;
  ddsi_typeinfo_t *result = ddsrt_malloc (sizeof (*result));
  if (result == NULL)
  {
    ret = DDS_RETCODE_OUT_OF_RESOURCES;
    goto err;
  }
  struct ddsi_type *minimal;
  if ((ret = ddsi_type_get_typeinfo_locked (gv, *type_c, result, &minimal)) != DDS_RETCODE_OK)
  {
    ddsrt_free (result);
    goto err;
  }

  /* The handle already owns its complete reference. Transfer the generated
     minimal reference only once the entire registration has succeeded. */
  ddsi_type_unref_locked (gv, *type_c);
  if ((ret = dynamic_type_require_resolved_locked (gv, minimal, &matches)) == DDS_RETCODE_OK)
  {
    ddsi_type_unref_locked (gv, *type_m);
    *type_m = minimal;
    *type_info = result;
  }
  else
  {
    ddsi_type_unref_locked (gv, minimal);
    ddsi_typeinfo_free (result);
  }

err:
  gv->typelib_match_updates = NULL;
  ddsrt_mutex_unlock (&gv->typelib_lock);
  /* Both representations and validation retries can name the same endpoint. */
  if (matches.count > 1)
    qsort (matches.endpoints, matches.count, sizeof (*matches.endpoints), compare_proxy_endpoints);
  for (uint32_t i = 0; i < matches.count; i++)
    if (i == 0 || matches.endpoints[i] != matches.endpoints[i - 1])
      ddsi_update_proxy_endpoint_matching (gv, matches.endpoints[i]);
  ddsrt_free (matches.endpoints);
  ddsi_thread_state_asleep (thrst);
  return ret;
}

struct ddsi_type *ddsi_dynamic_type_dup (const struct ddsi_type *src)
{
  assert (src->state == DDSI_TYPE_CONSTRUCTING);
  struct ddsi_type *dst = ddsrt_calloc (1, sizeof (*dst));
  dynamic_type_init (src->gv, dst, src->xt._d, src->xt.kind);
  ddsi_xt_copy (src->gv, &dst->xt, &src->xt);
  return dst;
}
