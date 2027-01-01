/* Arrays of descriptors with an index known only at run time.
 * V3D binds textures, images and buffers by numbers fixed at compile time. Each access
 * with a dynamic index becomes a binary tree of ifs with one constant access per element.
 * Out-of-range indices reach an existing element. SPDX-License-Identifier: MIT */
#include "nir.h"
#include "nir_builder.h"
#include "apr_nir.h"

/* What one access selects with: an array deref, or vulkan_resource_index. */
struct pick {
   nir_instr *instr;
   unsigned src;                    /* source of instr that names the descriptor */
   nir_deref_instr *deref;
   nir_intrinsic_instr *resource;
   nir_def *index;
   unsigned count;
};

static nir_src *
instr_src(nir_instr *instr, unsigned i)
{
   return instr->type == nir_instr_type_tex ? &nir_instr_as_tex(instr)->src[i].src
                                            : &nir_instr_as_intrinsic(instr)->src[i];
}

static bool
pick_deref(struct pick *p, nir_src *src)
{
   for (nir_deref_instr *d = nir_src_as_deref(*src); d && d->deref_type != nir_deref_type_var; d = nir_deref_instr_parent(d)) {
      if (d->deref_type != nir_deref_type_array)
         return false;
      if (!nir_src_is_const(d->arr.index)) {
         p->deref = d;
         p->index = d->arr.index.ssa;
         p->count = glsl_get_length(nir_deref_instr_parent(d)->type);
         return p->count > 0;
      }
   }
   return false;
}

static nir_deref_instr *
deref_with(nir_builder *b, nir_deref_instr *d, const nir_deref_instr *target, unsigned value)
{
   if (d->deref_type == nir_deref_type_var)
      return d;
   nir_deref_instr *parent = deref_with(b, nir_deref_instr_parent(d), target, value);
   return nir_build_deref_array(b, parent, d == target ? nir_imm_intN_t(b, value, d->def.bit_size) : d->arr.index.ssa);
}

static nir_def *
emit_one(nir_builder *b, const struct pick *p, unsigned value)
{
   nir_def *handle;
   if (p->deref) {
      handle = &deref_with(b, nir_src_as_deref(*instr_src(p->instr, p->src)), p->deref, value)->def;
   } else {
      nir_instr *r = nir_instr_clone(b->shader, &p->resource->instr);
      nir_def *constant = nir_imm_int(b, value);
      nir_builder_instr_insert(b, r);      /* sources can be rewritten only once inserted */
      nir_src_rewrite(&nir_instr_as_intrinsic(r)->src[0], constant);
      /* load_vulkan_descriptor is a no-op in this driver; channel 0 is the index. */
      handle = nir_trim_vector(b, &nir_instr_as_intrinsic(r)->def, instr_src(p->instr, p->src)->ssa->num_components);
   }
   nir_instr *c = nir_instr_clone(b->shader, p->instr);
   nir_builder_instr_insert(b, c);
   nir_src_rewrite(instr_src(c, p->src), handle);
   return nir_instr_def(c);
}

static nir_def *
emit_tree(nir_builder *b, const struct pick *p, unsigned lo, unsigned hi)
{
   if (hi - lo == 1)
      return emit_one(b, p, lo);
   const unsigned mid = (lo + hi) / 2;
   nir_push_if(b, nir_ult_imm(b, p->index, mid));
   nir_def *x = emit_tree(b, p, lo, mid);
   nir_push_else(b, NULL);
   nir_def *y = emit_tree(b, p, mid, hi);
   nir_pop_if(b, NULL);
   return x ? nir_if_phi(b, x, y) : NULL;
}

static bool
lower(nir_builder *b, nir_instr *instr, void *data)
{
   const struct apr_descriptor_arrays *o = data;
   struct pick p = { .instr = instr };
   bool found = false;

   if (instr->type == nir_instr_type_tex) {
      nir_tex_instr *t = nir_instr_as_tex(instr);
      for (p.src = 0; p.src < t->num_srcs; p.src++) {
         const nir_tex_src_type k = t->src[p.src].src_type;
         if ((k == nir_tex_src_texture_deref || k == nir_tex_src_sampler_deref) && pick_deref(&p, &t->src[p.src].src)) {
            found = true;
            break;
         }
      }
   } else if (instr->type == nir_instr_type_intrinsic) {
      nir_intrinsic_instr *i = nir_instr_as_intrinsic(instr);
      switch (i->intrinsic) {
      case nir_intrinsic_image_deref_load:
      case nir_intrinsic_image_deref_store:
      case nir_intrinsic_image_deref_atomic:
      case nir_intrinsic_image_deref_atomic_swap:
      case nir_intrinsic_image_deref_size:
      case nir_intrinsic_image_deref_samples:
         found = pick_deref(&p, &i->src[0]);
         break;
      case nir_intrinsic_store_ssbo:
         p.src = 1;
         FALLTHROUGH;
      case nir_intrinsic_load_ubo:
      case nir_intrinsic_load_ssbo:
      case nir_intrinsic_ssbo_atomic:
      case nir_intrinsic_ssbo_atomic_swap:
      case nir_intrinsic_get_ssbo_size: {
         nir_intrinsic_instr *r = nir_src_as_intrinsic(nir_src_for_ssa(nir_scalar_resolved(i->src[p.src].ssa, 0).def));
         while (r && r->intrinsic == nir_intrinsic_load_vulkan_descriptor)
            r = nir_src_as_intrinsic(nir_src_for_ssa(nir_scalar_resolved(r->src[0].ssa, 0).def));
         if (r && r->intrinsic == nir_intrinsic_vulkan_resource_index && !nir_src_is_const(r->src[0])) {
            p.resource = r;
            p.index = r->src[0].ssa;
            p.count = o->array_size(o->data, nir_intrinsic_desc_set(r), nir_intrinsic_binding(r));
            found = p.count > 0;
         }
         break;
      }
      default:
         break;
      }
   }
   if (!found)
      return false;

   b->cursor = nir_before_instr(instr);
   nir_def *value = emit_tree(b, &p, 0, p.count);
   nir_def *old = nir_instr_def(instr);
   if (old)
      nir_def_rewrite_uses(old, value);
   nir_instr_remove(instr);
   return true;
}

/* What is left of a dynamic vulkan_resource_index is its second channel, always 0. */
static bool
drop_index(nir_builder *b, nir_intrinsic_instr *i, UNUSED void *data)
{
   if (i->intrinsic != nir_intrinsic_vulkan_resource_index || nir_src_is_const(i->src[0]))
      return false;
   b->cursor = nir_before_instr(&i->instr);
   nir_def_replace(&i->def, nir_imm_zero(b, i->def.num_components, i->def.bit_size));
   return true;
}

bool
apr_nir_lower_descriptor_arrays(nir_shader *s, const struct apr_descriptor_arrays *o)
{
   bool progress = false;
   /* A texture and its sampler, or nested arrays, need one round each. */
   while (nir_shader_instructions_pass(s, lower, nir_metadata_none, (void *)o))
      progress = true;
   if (progress) {
      nir_shader_intrinsics_pass(s, drop_index, nir_metadata_control_flow, NULL);
      nir_opt_constant_folding(s);
      nir_opt_dce(s);
   }
   return progress;
}