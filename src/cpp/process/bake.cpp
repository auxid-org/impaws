// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.
module;

#include <auxid/macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

module impaws.process;

namespace impaws::internal::process
{
  namespace
  {
    using iamath::mat4;
    using iamath::quat;
    using iamath::vec3;

    constexpr usize NUMBERS = 12; ///< For each joint in each frame.

    struct Transform
    {
      vec3 translation{};
      quat rotation{};
      vec3 scale{1.0f, 1.0f, 1.0f};
    };

    /** @brief Reads one channel at times that only go up. */
    class AU_LIFETIME(arena) Track
    {
  public:
      explicit Track(const Channel AU_IN(arena) & channel) : m_channel(channel)
      {
      }

      /** @brief The values at @p time, @p N numbers. */
      template<usize N> auto at(f32 time) -> std::array<f32, N>
      {
        AU_REQUIRES(!m_channel.times.empty() && m_channel.values.size() == m_channel.times.size() * N);
        const usize count = m_channel.times.size();
        while (m_key + 1 < count && m_channel.times[m_key + 1] <= time)
          ++m_key;
        std::array<f32, N> out{};
        const bool is_between = m_key + 1 < count && time > m_channel.times[m_key];
        if (!is_between || m_channel.interpolation == Interpolation::Step)
        {
          for (usize i = 0; i < N; ++i)
            out[i] = m_channel.values[m_key * N + i];
          return out;
        }
        const f32 length = m_channel.times[m_key + 1] - m_channel.times[m_key];
        const f32 t = (time - m_channel.times[m_key]) / length;
        const bool has_tangents = m_channel.interpolation == Interpolation::CubicSpline &&
                                  m_channel.in_tangents.size() == m_channel.values.size() &&
                                  m_channel.out_tangents.size() == m_channel.values.size();
        if (N == 4 && !has_tangents)
          return between_rotations<N>(t);
        for (usize i = 0; i < N; ++i)
        {
          const f32 a = m_channel.values[m_key * N + i];
          const f32 b = m_channel.values[(m_key + 1) * N + i];
          if (!has_tangents)
          {
            out[i] = a + (b - a) * t;
            continue;
          }
          const f32 leave = m_channel.out_tangents[m_key * N + i] * length;
          const f32 arrive = m_channel.in_tangents[(m_key + 1) * N + i] * length;
          const f32 t2 = t * t;
          const f32 t3 = t2 * t;
          out[i] = (2.0f * t3 - 3.0f * t2 + 1.0f) * a + (t3 - 2.0f * t2 + t) * leave + (3.0f * t2 - 2.0f * t3) * b +
                   (t3 - t2) * arrive;
        }
        return out;
      }

  private:
      template<usize N> [[nodiscard]] auto between_rotations(f32 t) const -> std::array<f32, N>
      {
        std::array<f32, N> out{};
        if constexpr (N == 4)
        {
          const usize a = m_key * 4;
          const quat from{m_channel.values[a], m_channel.values[a + 1], m_channel.values[a + 2],
                          m_channel.values[a + 3]};
          const quat to{m_channel.values[a + 4], m_channel.values[a + 5], m_channel.values[a + 6],
                        m_channel.values[a + 7]};
          const quat q = iamath::slerp(from, to, t);
          out = {q.x, q.y, q.z, q.w};
        }
        return out;
      }

      Channel AU_IN(arena) m_channel;
      usize m_key{0};
    };

    /** @brief A node that a skeleton needs: a joint, or one above it. */
    struct Part
    {
      u32 node{0};
      u32 parent{INVALID_INDEX};                                              ///< Another part, which comes before it.
      std::array<u32, 3> tracks{INVALID_INDEX, INVALID_INDEX, INVALID_INDEX}; ///< As ChannelPath counts.
    };

    auto parts_of(const SceneData &scene, const Skeleton &skeleton) -> Vec<Part>
    {
      Vec<u8> is_needed;
      is_needed.resize(scene.nodes.size(), 0);
      for (const u32 joint : skeleton.joint_nodes)
        for (u32 node = joint; node != INVALID_INDEX && is_needed[node] == 0; node = scene.nodes[node].parent)
          is_needed[node] = 1;
      Vec<u32> part_of;
      part_of.resize(scene.nodes.size(), INVALID_INDEX);
      Vec<Part> out;
      for (u32 node = 0; node < scene.nodes.size(); ++node)
      {
        if (is_needed[node] == 0)
          continue;
        Part part;
        part.node = node;
        if (scene.nodes[node].parent != INVALID_INDEX)
          part.parent = part_of[scene.nodes[node].parent];
        part_of[node] = static_cast<u32>(out.size());
        out.push_back(part);
      }
      return out;
    }

    /** @brief How many frames a clip has: one at its start, and the last one at its end or just after it. */
    auto frames_of(f32 duration, f32 rate) -> f64
    {
      AU_EXAMPLE(frames_of(0.0f, 30.0f) == 1.0);
      AU_EXAMPLE(frames_of(1.0f, 30.0f) == 31.0);
      AU_EXAMPLE(frames_of(1.01f, 30.0f) == 32.0);
      return std::ceil(f64{duration} * rate - 1.0e-3) + 1.0;
    }

    /** @param left How many bytes the numbers may take. */
    auto bake_one(const SceneData &scene, u32 clip_index, u32 skeleton_index, const ProcessOptions &options, u64 left)
        -> Result<Option<Vec<f32>>>
    {
      AU_REQUIRES(clip_index < scene.clips.size() && skeleton_index < scene.skeletons.size());
      const AnimationClip &clip = scene.clips[clip_index];
      const Skeleton &skeleton = scene.skeletons[skeleton_index];
      Vec<Part> parts = parts_of(scene, skeleton);
      Vec<u32> part_of;
      part_of.resize(scene.nodes.size(), INVALID_INDEX);
      for (usize i = 0; i < parts.size(); ++i)
        part_of[parts[i].node] = static_cast<u32>(i);

      Vec<Track> tracks;
      for (const Channel &channel : clip.channels)
      {
        const u32 part = part_of[channel.node];
        const u32 path = static_cast<u32>(channel.path);
        const u32 width = channel.path == ChannelPath::Rotation ? 4 : 3;
        if (part == INVALID_INDEX || path > 2 || channel.width != width || channel.times.empty())
          continue;
        parts[part].tracks[path] = static_cast<u32>(tracks.size());
        tracks.push_back(Track(channel));
      }
      if (tracks.empty())
        return Option<Vec<f32>>(); // This clip is for something else.

      const f64 frames = frames_of(clip.duration, options.bake_frame_rate);
      const usize joints = skeleton.joint_nodes.size();
      // A broken file can name a joint more than once.
      const usize most = std::max(parts.size(), joints);
      if (!(frames * static_cast<f64>(most) * NUMBERS * sizeof(f32) <= static_cast<f64>(left)))
        return fail(Error::with_status(Status::LimitExceeded, String::format("clip {} is too long to be baked at {} "
                                                                             "frames per second",
                                                                             clip_index, options.bake_frame_rate)));
      Vec<f32> out;
      out.reserve(static_cast<usize>(frames) * joints * NUMBERS);
      Vec<Transform> locals;
      Vec<mat4> worlds;
      for (u64 frame = 0; frame < static_cast<u64>(frames); ++frame)
      {
        const f32 time = std::min(static_cast<f32>(static_cast<f64>(frame) / options.bake_frame_rate), clip.duration);
        locals.clear();
        worlds.clear();
        for (const Part &part : parts)
        {
          const Node &node = scene.nodes[part.node];
          Transform local{node.translation, node.rotation, node.scale};
          if (part.tracks[0] != INVALID_INDEX)
          {
            const std::array<f32, 3> v = tracks[part.tracks[0]].at<3>(time);
            local.translation = vec3{v[0], v[1], v[2]};
          }
          if (part.tracks[1] != INVALID_INDEX)
          {
            const std::array<f32, 4> v = tracks[part.tracks[1]].at<4>(time);
            local.rotation = unit_quat(iamath::vec4{v[0], v[1], v[2], v[3]});
          }
          if (part.tracks[2] != INVALID_INDEX)
          {
            const std::array<f32, 3> v = tracks[part.tracks[2]].at<3>(time);
            local.scale = vec3{v[0], v[1], v[2]};
          }
          const bool moves =
              part.tracks[0] != INVALID_INDEX || part.tracks[1] != INVALID_INDEX || part.tracks[2] != INVALID_INDEX;
          const mat4 matrix =
              moves ? iamath::compose(local.translation, local.rotation, local.scale) : node.local_matrix;
          const mat4 world = part.parent == INVALID_INDEX ? matrix : worlds[part.parent] * matrix;
          locals.push_back(local);
          worlds.push_back(world);
        }
        for (usize j = 0; j < joints; ++j)
        {
          const u32 part = part_of[skeleton.joint_nodes[j]];
          if (options.bake_layout == BakeLayout::SkinMatrices)
          {
            const std::array<f32, 16> n = iamath::to_numbers(worlds[part] * skeleton.inverse_bind[j]);
            for (usize column = 0; column < 4; ++column)
              for (usize row = 0; row < 3; ++row)
                out.push_back(n[column * 4 + row]);
            continue;
          }
          const Transform &local = locals[part];
          for (const f32 x :
               {local.translation.x, local.translation.y, local.translation.z, local.rotation.x, local.rotation.y,
                local.rotation.z, local.rotation.w, local.scale.x, local.scale.y, local.scale.z, 0.0f, 0.0f})
            out.push_back(x);
        }
      }
      for (const f32 x : out)
        if (!std::isfinite(x))
          return fail(Error::with_status(Status::ValidationFailed,
                                         String::format("clip {} has numbers that are too large", clip_index)));
      return Option<Vec<f32>>(std::move(out));
    }
  } // namespace

  auto bake(const Arena &AU_IN(arena) arena, const SceneData AU_IN(arena) & scene, const ProcessOptions &options)
      -> Result<SceneData AU_IN(arena)>
  {
    // A small file can have a clip of many days. The numbers are in memory twice while they are copied.
    u64 left = options.limits.max_arena_bytes / 8;
    Vec<BakedClip> clips;
    for (u32 c = 0; c < scene.clips.size(); ++c)
      for (u32 s = 0; s < scene.skeletons.size(); ++s)
      {
        const auto numbers = AU_TRY(bake_one(scene, c, s, options, left));
        if (!numbers)
          continue;
        left -= u64{numbers->size()} * sizeof(f32); // bake_one() takes no more than that.
        BakedClip clip;
        clip.clip = c;
        clip.skeleton = s;
        clip.frame_rate = options.bake_frame_rate;
        clip.joint_count = static_cast<u32>(scene.skeletons[s].joint_nodes.size());
        clip.frame_count = static_cast<u32>(numbers->size() / (usize{clip.joint_count} * NUMBERS));
        clip.layout = options.bake_layout;
        clip.data = AU_TRY(arena.keep(*numbers));
        clips.push_back(clip);
      }
    SceneData out = scene;
    out.baked_clips = AU_TRY(arena.keep(clips));
    return out;
  }
} // namespace impaws::internal::process
