#ifndef POSE3DS_H
#define POSE3DS_H

#include "3dscanm.h"
#include "3dscmdl.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Maps a running time onto the animation's own range: an animation that
 * plays once is clamped to [0, frame_count], a looping one wraps into
 * [0, frame_count). Returns `frame` unchanged if `anim` is NULL, has no frame
 * count, or `frame` is not finite.
 */
float pose_wrap_frame(const canm_animation *anim, float frame);

/*
 * Evaluates the skeleton of `model` at `frame` of a skeletal animation.
 *
 * Each bone starts from its bind-pose scale, rotation (Euler, radians,
 * applied as Rz * Ry * Rx) and translation. If `anim` has an element named
 * after the bone, the components it animates replace them: transform
 * elements per curve slot, quaternion transform elements per track
 * (quaternions are stored x, y, z, w). `anim` may be NULL for the bind pose.
 *
 * `world` receives bone_count row-major 3x4 matrices (the implicit fourth row
 * is 0 0 0 1), each the parent's world matrix times the bone's local matrix
 * (local linear part = rotation * scale). This is the composition the
 * stored inverse bind matrices of this ROM correspond to, whatever scaling
 * rule the model declares. `skin`, if not NULL, receives the world matrix
 * times the bone's inverse bind matrix, which maps bind-pose vertices to the
 * posed ones.
 *
 * `frame` is first mapped with pose_wrap_frame, so it may be a running time.
 *
 * Bones are matched to elements by name, so this takes time proportional to
 * bone_count * element_count; for playback resolve the matches once with
 * pose_bind and use pose_evaluate_bound. Returns ROM3DS_INVALID_ARGUMENT if the model
 * has no skeleton or `world` is NULL.
 */
rom3ds_result pose_evaluate(const cmdl_model *model, const canm_animation *anim,
                            float frame, float (*world)[12], float (*skin)[12]);

/*
 * Resolves, for each bone of `model`, the index of the same-named element of
 * `anim`, or -1 if there is none. `bindings` must hold bone_count entries. The
 * result is only valid for this model/animation pair.
 */
rom3ds_result pose_bind(const cmdl_model *model, const canm_animation *anim,
                        int32_t *bindings);

/*
 * Same as pose_evaluate, but takes the bone-to-element indices from pose_bind
 * instead of matching names. `anim` and `bindings` must not be NULL.
 */
rom3ds_result pose_evaluate_bound(const cmdl_model *model, const canm_animation *anim,
                                  const int32_t *bindings, float frame,
                                  float (*world)[12], float (*skin)[12]);

/*
 * Evaluates every bone's local transform at `frame` as separate components,
 * for exporting to formats that animate translation, rotation and scale. Row
 * i of `out` (bone_count rows) is: scale x, y, z; rotation quaternion x, y, z,
 * w; translation x, y, z. The rotation is the same as the one pose_evaluate
 * uses (Euler angles are converted, quaternion tracks used as evaluated), but
 * the quaternion's sign is not made continuous between frames. `anim`
 * may be NULL for the bind pose. `bindings` may be NULL or come from pose_bind
 * (then `anim` must not be NULL); `frame` is mapped with pose_wrap_frame.
 */
rom3ds_result pose_local_transforms(const cmdl_model *model, const canm_animation *anim,
                                    const int32_t *bindings, float frame, float (*out)[10]);

/*
 * Finds the bones a vertex is bound to: up to four entries of `bones`
 * (skeleton bone indices, already mapped through the submesh's bone table) with
 * their `weights` as stored (not normalized; zero weights are left out). Rigid
 * vertices have one bone at weight 1. Returns the number of entries, 0 if the
 * vertex is not skinned (no skinning, or no bone indices) and -1 if it names a
 * bone table entry or bone (below `bone_count`) that does not exist.
 */
int pose_vertex_influences(const cmdl_submesh *submesh, const cmdl_vertex_buffer *buffers,
                           uint32_t buffer_count, uint32_t vertex, uint32_t bone_count,
                           uint32_t bones[4], float weights[4]);

/*
 * Skins one vertex. `buffers` are the vertex buffers of the shape and
 * `submesh` the submesh the vertex is drawn with; `skin` holds the skinning
 * matrices from pose_evaluate, `skin_count` of them. The decoded position
 * plus `position_offset` is transformed by the bones the vertex is bound to
 * (their weighted sum for smooth skinning), and the normal, if there is one,
 * by the linear part of the same matrices and renormalized. `normal` may be
 * NULL; without a normal attribute it is set to zero. Vertices of a submesh
 * without skinning, or without bone indices, are copied unchanged.
 *
 * Returns 0 if the vertex has no position (the outputs are then zero), or names
 * a bone table entry or bone that does not exist, as the vertices of other
 * submeshes may (the outputs then hold the unskinned values).
 */
int pose_skin_vertex(const cmdl_submesh *submesh, const cmdl_vertex_buffer *buffers,
                     uint32_t buffer_count, uint32_t vertex, const float position_offset[3],
                     const float (*skin)[12], uint32_t skin_count, float position[3],
                     float normal[3]);

/*
 * Skins every vertex of submesh `submesh` of shape `shape`: pose_skin_vertex
 * for vertices 0 to the shape's vertex_count - 1. `skin` needs one matrix per
 * bone of the model. `positions` and, optionally, `normals` receive
 * vertex_count entries. A shape's submeshes share its vertices but have their
 * own bone tables, so only the vertices the submesh's indices refer to are
 * meaningful; if `valid` (vertex_count entries, may be NULL) is given, it is
 * set to 1 for the vertices that were skinned and 0 for those that were
 * copied unskinned.
 */
rom3ds_result pose_skin_shape(const cmdl_model *model, uint32_t shape, uint32_t submesh,
                              const float (*skin)[12], float (*positions)[3],
                              float (*normals)[3], unsigned char *valid);

#ifdef __cplusplus
}
#endif

#endif
