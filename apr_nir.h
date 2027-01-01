/* SPDX-License-Identifier: MIT */
#ifndef APR_NIR_H
#define APR_NIR_H
#include <stdbool.h>
struct nir_shader;
struct apr_descriptor_arrays {
   unsigned (*array_size)(const void *data, unsigned set, unsigned binding);
   const void *data;
};
bool apr_nir_lower_descriptor_arrays(struct nir_shader *s, const struct apr_descriptor_arrays *o);
#endif