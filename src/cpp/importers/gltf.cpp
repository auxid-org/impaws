// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

// glTF 2.0, as .gltf and .glb. cgltf has parsed the JSON, and everything that a file says about its buffers is checked
// here, where it is used.

module;

#include <impaws/math.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <utility>

module impaws.importers;

import impaws.gltf;

namespace impw::internal
{
  using namespace gltf;

  namespace
  {
    constexpr u32 MAX_SETS = 16;            ///< Of texture coordinates or colours of a mesh.
    constexpr u64 MAX_DRAWN = u64{1} << 31; ///< Vertices of all meshes, counted again for each mesh.
    constexpr f32 SHEAR = 1.0e-4f;          ///< How far from a right angle the axes of a node may be.
    constexpr std::array<StringView, 16> SUPPORTED{"KHR_lights_punctual",
                                                   "KHR_materials_anisotropy",
                                                   "KHR_materials_clearcoat",
                                                   "KHR_materials_emissive_strength",
                                                   "KHR_materials_ior",
                                                   "KHR_materials_iridescence",
                                                   "KHR_materials_pbrSpecularGlossiness",
                                                   "KHR_materials_sheen",
                                                   "KHR_materials_specular",
                                                   "KHR_materials_transmission",
                                                   "KHR_materials_unlit",
                                                   "KHR_materials_volume",
                                                   "KHR_mesh_quantization",
                                                   "KHR_texture_basisu",
                                                   "KHR_texture_transform",
                                                   "EXT_texture_webp"};

    auto is_supported(StringView extension) -> bool
    {
      AU_EXAMPLE(is_supported("KHR_materials_ior"));
      AU_EXAMPLE(!is_supported("KHR_draco_mesh_compression"));
      for (const StringView name : SUPPORTED)
        if (name == extension)
          return true;
      return false;
    }

    auto broken(StringView what) -> Error
    {
      return make_error(EStatus::ParseError, String::format("glTF: {}", what));
    }

    auto size_of(EComponent type) -> usize
    {
      switch (type)
      {
      case EComponent::I8:
      case EComponent::U8:
        return 1;
      case EComponent::I16:
      case EComponent::U16:
        return 2;
      case EComponent::U32:
      case EComponent::F32:
        return 4;
      }
      return 4;
    }

    auto read_u16(Span<const u8> bytes, usize at) -> u16
    {
      return static_cast<u16>(bytes[at] | bytes[at + 1] << 8);
    }

    auto read_number(Span<const u8> bytes, usize at, EComponent type, bool normalized) -> f32
    {
      switch (type)
      {
      case EComponent::I8: {
        const f32 x = static_cast<f32>(static_cast<i8>(bytes[at]));
        return normalized ? std::max(x / 127.0f, -1.0f) : x;
      }
      case EComponent::U8:
        return static_cast<f32>(bytes[at]) / (normalized ? 255.0f : 1.0f);
      case EComponent::I16: {
        const f32 x = static_cast<f32>(static_cast<i16>(read_u16(bytes, at)));
        return normalized ? std::max(x / 32767.0f, -1.0f) : x;
      }
      case EComponent::U16:
        return static_cast<f32>(read_u16(bytes, at)) / (normalized ? 65535.0f : 1.0f);
      case EComponent::U32:
        return static_cast<f32>(read_u32(bytes, at));
      case EComponent::F32:
        return read_f32(bytes, at);
      }
      return 0.0f;
    }

    // Only for the unsigned types.
    auto read_index(Span<const u8> bytes, usize at, EComponent type) -> u32
    {
      return type == EComponent::U8    ? u32{bytes[at]}
             : type == EComponent::U16 ? u32{read_u16(bytes, at)}
                                       : read_u32(bytes, at);
    }

    auto is_unsigned(EComponent type) -> bool
    {
      return type == EComponent::U8 || type == EComponent::U16 || type == EComponent::U32;
    }

    // ---- Buffers ----

    auto decode_data_uri(StringView uri) -> Option<Vec<u8>>
    {
      const usize comma = uri.find(',');
      if (comma == StringView::npos || !uri.substr(0, comma).ends_with(";base64"))
        return nullopt;
      return decode_base64(uri.substr(comma + 1));
    }

    /** @brief The buffers that aren't in the file itself. One that is missing only matters if something uses it. */
    auto load_buffers(const Document &document, const ImportOptions &options, Context &context) -> Vec<Option<Vec<u8>>>
    {
      Vec<Option<Vec<u8>>> out;
      for (usize i = 0; i < document.buffers.size(); ++i)
      {
        Option<Vec<u8>> data;
        const StringView uri = document.buffers[i].uri;
        if (uri.starts_with("data:"))
        {
          data = decode_data_uri(uri);
          if (!data)
            context.warn(String::format("glTF: buffer {} is not valid Base64", u64{i}));
        }
        else if (!uri.empty())
        {
          const auto path = resolve_reference("", unescape_uri(uri));
          if (path)
            data = context.read_file(*path, options);
          else
            context.warn(String::format("glTF: '{}' is outside the directory of the model, so it is not read",
                                        uri.substr(0, 200)));
        }
        out.push_back(std::move(data));
      }
      return out;
    }

    /** @brief The bytes of a file and of the buffers that it refers to. Nothing in it is read without a check. */
    class AU_LIFETIME(file) Buffers
    {
  public:
      Buffers(const Document &AU_IN(file) document, Span<const u8> AU_IN(file) bytes,
              const Vec<Option<Vec<u8>>> &AU_IN(file) loaded, const Limits &limits)
          : m_document(document), m_bytes(bytes), m_loaded(loaded), m_max_bytes(limits.max_arena_bytes),
            m_max_count(limits.max_indices)
      {
      }

      /** @brief The bytes of a buffer view. */
      [[nodiscard]] auto view(u32 index) const -> Result<Span<const u8> AU_IN(file)>
      {
        const View &view = m_document.views[index];
        const Buffer &buffer = m_document.buffers[view.buffer];
        Span<const u8> bytes;
        if (const auto &loaded = m_loaded[view.buffer]; loaded.has_value())
          bytes = Span<const u8>(*loaded);
        else if (view.buffer == 0 && buffer.uri.empty() && m_document.bin_size != 0)
          bytes = m_bytes.subspan(static_cast<usize>(m_document.bin_offset), static_cast<usize>(m_document.bin_size));
        else
          return fail(
              make_error(EStatus::IoError, String::format("glTF: the data of buffer {} is missing", view.buffer)));
        if (view.offset > bytes.size() || view.size > bytes.size() - view.offset)
          return fail(broken(String::format("buffer view {} goes past the end of its buffer", index)));
        return bytes.subspan(static_cast<usize>(view.offset), static_cast<usize>(view.size));
      }

      /** @brief All numbers of an accessor, which has @p components of them for each element. */
      [[nodiscard]] auto floats(u32 index, u32 components) const -> Result<Vec<f32>>
      {
        const Accessor &from = m_document.accessors[index];
        AU_TRY_DISCARD(check(index, components));
        Vec<f32> out;
        out.resize(static_cast<usize>(from.count) * components, 0.0f);
        const usize size = size_of(from.component);
        if (from.view != INVALID_INDEX)
        {
          const auto bytes = AU_TRY(elements(from.view, from.offset, from.stride, from.count, size * components));
          for (usize i = 0; i < from.count; ++i)
            for (usize c = 0; c < components; ++c)
              out[i * components + c] =
                  read_number(bytes, i * static_cast<usize>(from.stride) + c * size, from.component, from.normalized);
        }
        if (from.sparse)
        {
          const Vec<u32> places = AU_TRY(sparse_places(from));
          const auto bytes = AU_TRY(elements(from.sparse->values_view, from.sparse->values_offset, size * components,
                                             places.size(), size * components));
          for (usize i = 0; i < places.size(); ++i)
            for (usize c = 0; c < components; ++c)
              out[usize{places[i]} * components + c] =
                  read_number(bytes, (i * components + c) * size, from.component, from.normalized);
        }
        return out;
      }

      /** @brief The same for unsigned integers. */
      [[nodiscard]] auto integers(u32 index, u32 components) const -> Result<Vec<u32>>
      {
        const Accessor &from = m_document.accessors[index];
        AU_TRY_DISCARD(check(index, components));
        if (!is_unsigned(from.component))
          return fail(broken(String::format("accessor {} should have unsigned integers", index)));
        Vec<u32> out;
        out.resize(static_cast<usize>(from.count) * components, 0);
        const usize size = size_of(from.component);
        if (from.view != INVALID_INDEX)
        {
          const auto bytes = AU_TRY(elements(from.view, from.offset, from.stride, from.count, size * components));
          for (usize i = 0; i < from.count; ++i)
            for (usize c = 0; c < components; ++c)
              out[i * components + c] =
                  read_index(bytes, i * static_cast<usize>(from.stride) + c * size, from.component);
        }
        if (from.sparse)
        {
          const Vec<u32> places = AU_TRY(sparse_places(from));
          const auto bytes = AU_TRY(elements(from.sparse->values_view, from.sparse->values_offset, size * components,
                                             places.size(), size * components));
          for (usize i = 0; i < places.size(); ++i)
            for (usize c = 0; c < components; ++c)
              out[usize{places[i]} * components + c] = read_index(bytes, (i * components + c) * size, from.component);
        }
        return out;
      }

  private:
      /** @brief Checks what both readers need, before they take any memory. */
      [[nodiscard]] auto check(u32 index, u32 components) const -> Result<void>
      {
        const Accessor &from = m_document.accessors[index];
        if (from.components != components)
          return fail(broken(String::format("accessor {} has {} numbers for each element, and not {}", index,
                                            from.components, components)));
        if (from.count > m_max_count || from.count * components * 4 > m_max_bytes)
          return fail(
              make_error(EStatus::LimitExceeded, String::format("glTF: accessor {} is larger than the limit", index)));
        return {};
      }

      /**
       * @brief The part of a view that starts at @p offset, if @p count elements of @p size bytes are in it.
       *
       * All of these numbers come from the file, so nothing is multiplied before it is known to fit.
       */
      [[nodiscard]] auto elements(u32 view_index, u64 offset, u64 stride, u64 count, usize size) const
          -> Result<Span<const u8> AU_IN(file)>
      {
        const auto bytes = AU_TRY(view(view_index));
        if (count == 0)
          return Span<const u8>();
        if (offset > bytes.size() || size > bytes.size() - offset)
          return fail(broken(String::format("an accessor goes past the end of buffer view {}", view_index)));
        const u64 rest = bytes.size() - offset - size;
        if (count > 1 && stride > rest / (count - 1))
          return fail(broken(String::format("an accessor goes past the end of buffer view {}", view_index)));
        return bytes.subspan(static_cast<usize>(offset));
      }

      /** @brief Which elements a sparse accessor replaces. All of them exist. */
      [[nodiscard]] auto sparse_places(const Accessor &from) const -> Result<Vec<u32>>
      {
        if (!from.sparse)
          return Vec<u32>();
        const Sparse &sparse = *from.sparse;
        if (sparse.count > from.count || !is_unsigned(sparse.indices_type))
          return fail(broken("a sparse accessor is not valid"));
        const usize size = size_of(sparse.indices_type);
        const auto bytes = AU_TRY(elements(sparse.indices_view, sparse.indices_offset, size, sparse.count, size));
        Vec<u32> out;
        for (usize i = 0; i < sparse.count; ++i)
        {
          const u32 place = read_index(bytes, i * size, sparse.indices_type);
          if (place >= from.count)
            return fail(broken("a sparse accessor replaces an element that is not there"));
          out.push_back(place);
        }
        return out;
      }

      const Document &AU_IN(file) m_document;
      Span<const u8> AU_IN(file) m_bytes;
      const Vec<Option<Vec<u8>>> &AU_IN(file) m_loaded;
      u64 m_max_bytes;
      u64 m_max_count;
    };

    // ---- Small conversions ----

    auto to_vec3(const Vec<f32> &from) -> Vec<glm::vec3>
    {
      Vec<glm::vec3> out;
      out.reserve(from.size() / 3);
      for (usize i = 0; i + 2 < from.size(); i += 3)
        out.push_back(math::vec3(from[i], from[i + 1], from[i + 2]));
      return out;
    }

    auto to_vec2(const Vec<f32> &from) -> Vec<glm::vec2>
    {
      Vec<glm::vec2> out;
      out.reserve(from.size() / 2);
      for (usize i = 0; i + 1 < from.size(); i += 2)
        out.push_back(math::vec2(from[i], from[i + 1]));
      return out;
    }

    /** @brief From three or four numbers for each element. The fourth is 1 if it isn't there. */
    auto to_vec4(const Vec<f32> &from, u32 components) -> Vec<glm::vec4>
    {
      Vec<glm::vec4> out;
      out.reserve(from.size() / components);
      for (usize i = 0; i + components <= from.size(); i += components)
        out.push_back(math::vec4(from[i], from[i + 1], from[i + 2], components == 4 ? from[i + 3] : 1.0f));
      return out;
    }

    auto to_mat4(const Vec<f32> &from) -> Vec<glm::mat4>
    {
      Vec<glm::mat4> out;
      for (usize i = 0; i + 15 < from.size(); i += 16)
      {
        std::array<f32, 16> m{};
        for (usize k = 0; k < 16; ++k)
          m[k] = from[i + k];
        out.push_back(math::mat4(m));
      }
      return out;
    }

    /** @brief The rotation with length 1, or no rotation if it has none. */
    auto unit_quat(const glm::vec4 &q) -> glm::quat
    {
      const f64 length = std::sqrt(f64{q.x} * q.x + f64{q.y} * q.y + f64{q.z} * q.z + f64{q.w} * q.w);
      if (!(length > 0.0) || !std::isfinite(length))
        return math::NO_ROTATION;
      return math::quat(static_cast<f32>(q.x / length), static_cast<f32>(q.y / length), static_cast<f32>(q.z / length),
                        static_cast<f32>(q.w / length));
    }

    auto dot(const glm::vec3 &a, const glm::vec3 &b) -> f32
    {
      return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    auto cross(const glm::vec3 &a, const glm::vec3 &b) -> glm::vec3
    {
      return math::vec3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
    }

    auto length_of(const glm::vec3 &v) -> f32
    {
      return static_cast<f32>(std::sqrt(f64{v.x} * v.x + f64{v.y} * v.y + f64{v.z} * v.z));
    }

    /** @brief Splits the matrix of a node into its translation, rotation and scale, as far as that is possible. */
    auto split_matrix(const std::array<f32, 16> &m, Node &node) -> void
    {
      const glm::vec3 x = math::vec3(m[0], m[1], m[2]);
      const glm::vec3 y = math::vec3(m[4], m[5], m[6]);
      const glm::vec3 z = math::vec3(m[8], m[9], m[10]);
      node.local_matrix = math::mat4(m);
      node.translation = math::vec3(m[12], m[13], m[14]);
      node.scale = math::vec3(length_of(x), length_of(y), length_of(z));
      const auto ux = unit(x);
      const auto uy = unit(y);
      const auto uz = unit(z);
      if (!ux || !uy || !uz)
      {
        // Flat: which way the axis without a length points can't be known.
        node.flags = node.flags | ENodeFlags::NonTrs;
        return;
      }
      if (std::fabs(dot(*ux, *uy)) > SHEAR || std::fabs(dot(*uy, *uz)) > SHEAR || std::fabs(dot(*uz, *ux)) > SHEAR)
        node.flags = node.flags | ENodeFlags::NonTrs;

      // The closest right angles, starting from x. A mirror is one negative scale.
      glm::vec3 a = *ux;
      const auto c = unit(cross(a, *uy));
      if (!c)
        return; // x and y are the same direction.
      const glm::vec3 b = cross(*c, a);
      if (dot(*c, *uz) < 0.0f)
      {
        a = math::vec3(-a.x, -a.y, -a.z);
        node.scale.x = -node.scale.x;
        node.rotation = math::quat_from_axes(a, b, math::vec3(-c->x, -c->y, -c->z));
        return;
      }
      node.rotation = math::quat_from_axes(a, b, *c);
    }

    /** @brief The corners of single triangles, lines or points, from those of strips, fans and loops. */
    auto unroll(EMode mode, const Vec<u32> &from) -> Vec<u32>
    {
      AU_EXAMPLE(unroll(EMode::TriangleStrip, Vec<u32>{0, 1, 2, 3}) == Vec<u32>{0, 1, 2, 1, 3, 2});
      AU_EXAMPLE(unroll(EMode::LineLoop, Vec<u32>{0, 1, 2}) == Vec<u32>{0, 1, 1, 2, 2, 0});
      AU_EXAMPLE(unroll(EMode::Triangles, Vec<u32>{0, 1, 2, 3}).size() == 3);
      Vec<u32> out;
      const usize count = from.size();
      switch (mode)
      {
      case EMode::Points:
        for (const u32 index : from)
          out.push_back(index);
        break;
      case EMode::Lines:
        for (usize i = 0; i + 1 < count; i += 2)
        {
          out.push_back(from[i]);
          out.push_back(from[i + 1]);
        }
        break;
      case EMode::LineStrip:
      case EMode::LineLoop:
        for (usize i = 0; i + 1 < count; ++i)
        {
          out.push_back(from[i]);
          out.push_back(from[i + 1]);
        }
        if (mode == EMode::LineLoop && count > 2)
        {
          out.push_back(from[count - 1]);
          out.push_back(from[0]);
        }
        break;
      case EMode::Triangles:
        for (usize i = 0; i + 2 < count; i += 3)
        {
          out.push_back(from[i]);
          out.push_back(from[i + 1]);
          out.push_back(from[i + 2]);
        }
        break;
      case EMode::TriangleStrip:
        for (usize i = 0; i + 2 < count; ++i)
        {
          // Every second one has to be turned over to face the same way.
          out.push_back(from[i]);
          out.push_back(from[i + 1 + i % 2]);
          out.push_back(from[i + 2 - i % 2]);
        }
        break;
      case EMode::TriangleFan:
        for (usize i = 1; i + 1 < count; ++i)
        {
          out.push_back(from[i]);
          out.push_back(from[i + 1]);
          out.push_back(from[0]);
        }
        break;
      }
      return out;
    }

    auto primitive_of(EMode mode) -> EPrimitive
    {
      switch (mode)
      {
      case EMode::Points:
        return EPrimitive::Points;
      case EMode::Lines:
      case EMode::LineLoop:
      case EMode::LineStrip:
        return EPrimitive::Lines;
      case EMode::Triangles:
      case EMode::TriangleStrip:
      case EMode::TriangleFan:
        return EPrimitive::Triangles;
      }
      return EPrimitive::Triangles;
    }

    auto find(const Vec<Attribute> &attributes, EAttribute kind, u32 set) -> u32
    {
      for (const Attribute &attribute : attributes)
        if (attribute.kind == kind && attribute.set == set)
          return attribute.accessor;
      return INVALID_INDEX;
    }

    // ---- The scene ----

    /** @brief What everything below reads from. */
    struct AU_LIFETIME(file) Source
    {
      const Document &AU_IN(file) document;
      const Buffers AU_IN(file) & AU_IN(file) buffers;
      const Limits &AU_IN(file) limits;
    };

    /** @brief How the joints of a skin are numbered in its skeleton. */
    struct Joints
    {
      u32 skeleton{INVALID_INDEX};
      Vec<u32> new_index{}; ///< For each joint of the skin.
    };

    class AU_LIFETIME(arena) SceneBuilder
    {
  public:
      explicit SceneBuilder(const Arena &AU_IN(arena) arena) : m_arena(arena)
      {
      }

      auto build(const Source &in, const ImportOptions &options, Context &context) -> Result<SceneData AU_IN(arena)>;

  private:
      auto order_nodes(const Source &in, const ImportOptions &options) -> Result<void>;
      auto add_images(const Source &in, Context &context) -> Result<void>;
      auto add_materials(const Source &in) -> Result<void>;
      auto add_cameras_and_lights(const Source &in) -> Result<void>;
      auto add_node(const Source &in, u32 index, Context &context) -> Result<void>;
      auto add_meshes(const Source &in, u32 node, Context &context) -> Result<Span<const u32> AU_IN(arena)>;
      auto add_primitive(const Source &in, u32 node, const Primitive &from, Context &context) -> Result<void>;
      auto add_skin(const Source &in, u32 skin) -> Result<void>;
      auto add_weights(const Source &in, const Primitive &from, u32 skin, Mesh AU_IN(arena) & mesh, Context &context)
          -> Result<void>;
      auto add_morph_targets(const Source &in, u32 node, const Primitive &from, Mesh AU_IN(arena) & mesh,
                             Context &context) -> Result<void>;
      auto add_custom(const Source &in, const Primitive &from, Mesh AU_IN(arena) & mesh, Context &context)
          -> Result<void>;
      auto add_clip(const Source &in, const AnimationRecord &from, Context &context) -> Result<void>;
      auto make_channel(const Source &in, const ChannelRecord &from, u32 width, Context &context)
          -> Result<Channel AU_IN(arena)>;
      auto metadata_of(StringView extras) -> Result<MetaRange>;

      /** @brief The vectors of an accessor. Many meshes can share them, so they are only read once. */
      auto vectors3(const Source &in, u32 accessor) -> Result<Span<const glm::vec3> AU_IN(arena)>
      {
        if (const auto known = m_vectors3_of.get(accessor))
          return m_vectors3[known->get()];
        const Vec<f32> numbers = AU_TRY(in.buffers.floats(accessor, 3));
        const Span<const glm::vec3> kept = AU_TRY(m_arena.keep(to_vec3(numbers)));
        m_vectors3_of.insert_or_assign(accessor, static_cast<u32>(m_vectors3.size()));
        m_vectors3.push_back(kept);
        return kept;
      }

      auto vectors2(const Source &in, u32 accessor) -> Result<Span<const glm::vec2> AU_IN(arena)>
      {
        if (const auto known = m_vectors2_of.get(accessor))
          return m_vectors2[known->get()];
        const Vec<f32> numbers = AU_TRY(in.buffers.floats(accessor, 2));
        const Span<const glm::vec2> kept = AU_TRY(m_arena.keep(to_vec2(numbers)));
        m_vectors2_of.insert_or_assign(accessor, static_cast<u32>(m_vectors2.size()));
        m_vectors2.push_back(kept);
        return kept;
      }

      auto vectors4(const Source &in, u32 accessor) -> Result<Span<const glm::vec4> AU_IN(arena)>
      {
        if (const auto known = m_vectors4_of.get(accessor))
          return m_vectors4[known->get()];
        const u32 components = in.document.accessors[accessor].components == 3 ? 3 : 4;
        const Vec<f32> numbers = AU_TRY(in.buffers.floats(accessor, components));
        const Span<const glm::vec4> kept = AU_TRY(m_arena.keep(to_vec4(numbers, components)));
        m_vectors4_of.insert_or_assign(accessor, static_cast<u32>(m_vectors4.size()));
        m_vectors4.push_back(kept);
        return kept;
      }

      /** @brief Only the elements at @p places. For points, which have no indices in a scene. */
      template<typename T>
      auto pick(Span<const T> AU_IN(arena) from, const Vec<u32> &places) const -> Result<Span<const T> AU_IN(arena)>
      {
        if (from.empty())
          return from;
        Vec<T> out;
        for (const u32 place : places)
          out.push_back(from[place]);
        return m_arena.keep(out);
      }

      const Arena &AU_IN(arena) m_arena;
      Vec<Span<const glm::vec2> AU_IN(arena)> m_vectors2{};
      HashMap<u32, u32> m_vectors2_of{}; ///< By accessor.
      Vec<Span<const glm::vec3> AU_IN(arena)> m_vectors3{};
      HashMap<u32, u32> m_vectors3_of{}; ///< By accessor.
      Vec<Span<const glm::vec4> AU_IN(arena)> m_vectors4{};
      HashMap<u32, u32> m_vectors4_of{}; ///< By accessor.

      Vec<u32> m_order{};   ///< The nodes of the file, in the order of the scene.
      Vec<u32> m_place{};   ///< Where each node of the file is in the scene, or INVALID_INDEX.
      Vec<u32> m_parents{}; ///< For each node of the scene.
      Vec<u32> m_roots{};
      Welder<3> m_drawn{}; ///< Which mesh, skin and weights belong together.
      Vec<Span<const u32> AU_IN(arena)> m_drawn_meshes{};
      HashMap<u32, Joints> m_joints{}; ///< By skin.
      u64 m_vertices{0};
      u32 m_default_material{INVALID_INDEX};

      Vec<Node AU_IN(arena)> m_nodes{};
      Vec<Mesh AU_IN(arena)> m_meshes{};
      Vec<Material AU_IN(arena)> m_materials{};
      Vec<Texture AU_IN(arena)> m_textures{};
      Vec<ImageData AU_IN(arena)> m_images{};
      Vec<Skeleton AU_IN(arena)> m_skeletons{};
      Vec<AnimationClip AU_IN(arena)> m_clips{};
      Vec<Camera AU_IN(arena)> m_cameras{};
      Vec<Light AU_IN(arena)> m_lights{};
      Vec<MetadataEntry AU_IN(arena)> m_metadata{};
    };

    auto SceneBuilder::metadata_of(StringView extras) -> Result<MetaRange>
    {
      if (extras.empty())
        return MetaRange{};
      const u32 begin = static_cast<u32>(m_metadata.size());
      MetadataEntry entry{};
      entry.key = "extras";
      entry.type = EMetaType::String;
      entry.string = AU_TRY(m_arena.keep_text(extras));
      m_metadata.push_back(entry);
      return MetaRange{begin, 1};
    }

    // Parents come before their children, and the whole branch of a child before the next child.
    auto SceneBuilder::order_nodes(const Source &in, const ImportOptions &options) -> Result<void>
    {
      const Document &document = in.document;
      Vec<u32> roots;
      if (options.scene_index != INVALID_INDEX && options.scene_index >= document.scenes.size())
        return fail(make_error(EStatus::InvalidArgument,
                               String::format("glTF: there is no scene {} in the file", options.scene_index)));
      if (document.scenes.empty())
      {
        for (usize i = 0; i < document.nodes.size(); ++i)
          if (!document.nodes[i].is_child)
            roots.push_back(static_cast<u32>(i));
      }
      else
      {
        const u32 scene = options.scene_index != INVALID_INDEX ? options.scene_index
                          : document.scene != INVALID_INDEX    ? document.scene
                                                               : 0;
        for (const u32 node : document.scenes[scene].nodes)
          roots.push_back(node);
      }

      struct Waiting
      {
        u32 node{0};
        u32 parent{INVALID_INDEX};
        u32 depth{1};
      };

      m_place.resize(document.nodes.size(), INVALID_INDEX);
      Vec<Waiting> waiting;
      for (usize i = roots.size(); i > 0; --i)
        waiting.push_back(Waiting{roots[i - 1]});
      while (!waiting.empty())
      {
        const Waiting next = waiting[waiting.size() - 1];
        waiting.pop_back();
        if (m_place[next.node] != INVALID_INDEX)
          return fail(broken(String::format("node {} is in the scene twice", next.node)));
        if (next.depth > in.limits.max_node_depth)
          return fail(make_error(EStatus::LimitExceeded,
                                 String::format("glTF: the nodes are more than {} deep", in.limits.max_node_depth)));
        const u32 place = static_cast<u32>(m_order.size());
        m_place[next.node] = place;
        m_order.push_back(next.node);
        m_parents.push_back(next.parent);
        if (next.parent == INVALID_INDEX)
          m_roots.push_back(place);
        const Vec<u32> &children = document.nodes[next.node].children;
        for (usize i = children.size(); i > 0; --i)
          waiting.push_back(Waiting{children[i - 1], place, next.depth + 1});
      }
      return {};
    }

    auto SceneBuilder::add_images(const Source &in, Context &context) -> Result<void>
    {
      for (usize i = 0; i < in.document.images.size(); ++i)
      {
        const ImageRecord &from = in.document.images[i];
        ImageData image{};
        image.name = AU_TRY(m_arena.keep_text(from.name));
        image.metadata = AU_TRY(metadata_of(from.extras));
        const StringView uri = from.uri;
        if (from.view != INVALID_INDEX || uri.starts_with("data:"))
        {
          Vec<u8> bytes;
          if (from.view != INVALID_INDEX)
          {
            for (const u8 byte : AU_TRY(in.buffers.view(from.view)))
              bytes.push_back(byte);
          }
          else if (auto decoded = decode_data_uri(uri))
            bytes = std::move(*decoded);
          else
            context.warn(String::format("glTF: image {} is not valid Base64", u64{i}));
          image.bytes = AU_TRY(m_arena.keep_bytes(bytes));
          image.encoding = encoding_of(image.bytes);
        }
        else
        {
          image.source = EImageSource::External;
          if (const auto path = resolve_reference("", unescape_uri(uri)))
          {
            image.uri = AU_TRY(m_arena.keep_text(*path));
            image.encoding = encoding_of(StringView(*path));
          }
          else
            context.warn(String::format("glTF: image {} is outside the directory of the model, so its path is left out",
                                        u64{i}));
        }
        m_images.push_back(image);
      }
      for (const TextureRecord &from : in.document.textures)
      {
        Texture texture{};
        texture.name = AU_TRY(m_arena.keep_text(from.name));
        texture.image = from.image;
        texture.sampler = from.sampler;
        texture.metadata = AU_TRY(metadata_of(from.extras));
        m_textures.push_back(texture);
      }
      return {};
    }

    auto SceneBuilder::add_materials(const Source &in) -> Result<void>
    {
      for (const MaterialRecord &from : in.document.materials)
      {
        Material material = from.data;
        material.name = AU_TRY(m_arena.keep_text(from.name));
        material.metadata = AU_TRY(metadata_of(from.extras));
        m_materials.push_back(material);
      }
      return {};
    }

    auto SceneBuilder::add_cameras_and_lights(const Source &in) -> Result<void>
    {
      for (const CameraRecord &from : in.document.cameras)
      {
        Camera camera = from.data;
        camera.name = AU_TRY(m_arena.keep_text(from.name));
        camera.metadata = AU_TRY(metadata_of(from.extras));
        m_cameras.push_back(camera);
      }
      for (const LightRecord &from : in.document.lights)
      {
        Light light = from.data;
        light.name = AU_TRY(m_arena.keep_text(from.name));
        light.metadata = AU_TRY(metadata_of(from.extras));
        m_lights.push_back(light);
      }
      return {};
    }

    auto SceneBuilder::add_node(const Source &in, u32 index, Context &context) -> Result<void>
    {
      const NodeRecord &from = in.document.nodes[m_order[index]];
      Node node{};
      node.name = AU_TRY(m_arena.keep_text(from.name));
      node.parent = m_parents[index];
      node.camera = from.camera;
      node.light = from.light;
      node.metadata = AU_TRY(metadata_of(from.extras));

      Vec<u32> children;
      for (const u32 child : from.children)
        children.push_back(m_place[child]);
      node.children = AU_TRY(m_arena.keep(children));

      if (from.matrix)
        split_matrix(*from.matrix, node);
      else
      {
        node.translation = from.translation;
        node.rotation = unit_quat(from.rotation);
        node.scale = from.scale;
        node.local_matrix = math::compose(node.translation, node.rotation, node.scale);
      }
      node.world_matrix = node.parent == INVALID_INDEX
                              ? node.local_matrix
                              : math::multiply(m_nodes[node.parent].world_matrix, node.local_matrix);
      if (from.mesh != INVALID_INDEX)
        node.meshes = AU_TRY(add_meshes(in, m_order[index], context));
      m_nodes.push_back(node);
      return {};
    }

    // Nodes with the same mesh share it, unless they have another skin or other weights.
    auto SceneBuilder::add_meshes(const Source &in, u32 node, Context &context) -> Result<Span<const u32> AU_IN(arena)>
    {
      const NodeRecord &from = in.document.nodes[node];
      const auto [drawn, is_new] = m_drawn.add({from.mesh, from.skin, from.weights.empty() ? INVALID_INDEX : node});
      if (!is_new)
        return m_drawn_meshes[drawn];
      if (from.skin != INVALID_INDEX)
        AU_TRY_DISCARD(add_skin(in, from.skin));
      const u32 first = static_cast<u32>(m_meshes.size());
      for (const Primitive &primitive : in.document.meshes[from.mesh].primitives)
        AU_TRY_DISCARD(add_primitive(in, node, primitive, context));
      Vec<u32> added;
      for (u32 i = first; i < m_meshes.size(); ++i)
        added.push_back(i);
      const Span<const u32> kept = AU_TRY(m_arena.keep(added));
      m_drawn_meshes.push_back(kept);
      return kept;
    }

    auto SceneBuilder::add_primitive(const Source &in, u32 node, const Primitive &from, Context &context)
        -> Result<void>
    {
      const NodeRecord &owner = in.document.nodes[node];
      const MeshRecord &record = in.document.meshes[owner.mesh];
      const u32 position = find(from.attributes, EAttribute::Position, 0);
      if (position == INVALID_INDEX)
      {
        context.warn(String::format("glTF: a part of mesh {} has no positions, so it is left out", owner.mesh));
        return {};
      }
      const u64 count = in.document.accessors[position].count;
      m_vertices += count;
      if (count > in.limits.max_vertices || m_vertices > MAX_DRAWN)
        return fail(make_error(EStatus::LimitExceeded, String("glTF: there are more vertices than the limit")));
      for (const Attribute &attribute : from.attributes)
        if (in.document.accessors[attribute.accessor].count != count)
          return fail(broken(String::format("the attributes of mesh {} have different lengths", owner.mesh)));

      Vec<u32> corners;
      if (from.indices != INVALID_INDEX)
        corners = AU_TRY(in.buffers.integers(from.indices, 1));
      else
        for (u32 i = 0; i < count; ++i)
          corners.push_back(i);
      for (const u32 corner : corners)
        if (corner >= count)
          return fail(broken(String::format("an index of mesh {} is out of range", owner.mesh)));
      const Vec<u32> indices = unroll(from.mode, corners);
      if (indices.empty())
      {
        context.warn(String::format("glTF: a part of mesh {} is empty, so it is left out", owner.mesh));
        return {};
      }

      Mesh mesh{};
      mesh.name = AU_TRY(m_arena.keep_text(record.name));
      mesh.metadata = AU_TRY(metadata_of(record.extras));
      mesh.primitive = primitive_of(from.mode);
      mesh.vertex_count = static_cast<u32>(count);
      mesh.material = from.material;
      if (mesh.material == INVALID_INDEX)
      {
        if (m_default_material == INVALID_INDEX)
        {
          Material material{};
          material.name = "default";
          m_default_material = static_cast<u32>(m_materials.size());
          m_materials.push_back(material);
        }
        mesh.material = m_default_material;
      }
      mesh.positions = AU_TRY(vectors3(in, position));
      if (const u32 normal = find(from.attributes, EAttribute::Normal, 0); normal != INVALID_INDEX)
        mesh.normals = AU_TRY(vectors3(in, normal));
      if (const u32 tangent = find(from.attributes, EAttribute::Tangent, 0); tangent != INVALID_INDEX)
        mesh.tangents = AU_TRY(vectors4(in, tangent));

      u32 uv_sets = 0;
      u32 color_sets = 0;
      for (const Attribute &attribute : from.attributes)
      {
        if (attribute.kind != EAttribute::TexCoord && attribute.kind != EAttribute::Color)
          continue;
        if (attribute.set >= MAX_SETS)
        {
          context.warn(String::format("glTF: {} of mesh {} is left out, because the limit is {}",
                                      StringView(attribute.name).substr(0, 60), owner.mesh, MAX_SETS));
          continue;
        }
        u32 &sets = attribute.kind == EAttribute::TexCoord ? uv_sets : color_sets;
        sets = std::max(sets, attribute.set + 1);
      }
      Vec<UvSet> uvs;
      for (u32 i = 0; i < uv_sets; ++i)
      {
        UvSet set{};
        // Materials refer to a set by its number, so one that is missing in between has to be there too.
        if (const u32 accessor = find(from.attributes, EAttribute::TexCoord, i); accessor != INVALID_INDEX)
          set.uv = AU_TRY(vectors2(in, accessor));
        else
        {
          Vec<glm::vec2> zeros;
          zeros.resize(static_cast<usize>(count));
          set.uv = AU_TRY(m_arena.keep(zeros));
        }
        uvs.push_back(set);
      }
      Vec<ColorSet> colors;
      for (u32 i = 0; i < color_sets; ++i)
      {
        const u32 accessor = find(from.attributes, EAttribute::Color, i);
        if (accessor == INVALID_INDEX)
          continue;
        ColorSet set{};
        set.rgba = AU_TRY(vectors4(in, accessor));
        colors.push_back(set);
      }

      if (owner.skin != INVALID_INDEX)
        AU_TRY_DISCARD(add_weights(in, from, owner.skin, mesh, context));
      AU_TRY_DISCARD(add_morph_targets(in, node, from, mesh, context));
      AU_TRY_DISCARD(add_custom(in, from, mesh, context));

      if (mesh.primitive != EPrimitive::Points)
        mesh.indices = AU_TRY(keep_indices(m_arena, indices, static_cast<usize>(count)));
      else if (from.indices != INVALID_INDEX)
      {
        mesh.vertex_count = static_cast<u32>(indices.size());
        m_vertices += indices.size();
        mesh.positions = AU_TRY(pick(mesh.positions, indices));
        mesh.normals = AU_TRY(pick(mesh.normals, indices));
        mesh.tangents = AU_TRY(pick(mesh.tangents, indices));
        for (UvSet &set : uvs)
          set.uv = AU_TRY(pick(set.uv, indices));
        for (ColorSet &set : colors)
          set.rgba = AU_TRY(pick(set.rgba, indices));
        if (!mesh.custom.empty() || !mesh.skin.empty() || !mesh.morph_targets.empty())
          context.warn(String::format("glTF: the points of mesh {} have indices, so their weights, morph targets and "
                                      "custom attributes are left out",
                                      owner.mesh));
        mesh.custom = {};
        mesh.skin = {};
        mesh.skeleton = INVALID_INDEX;
        mesh.morph_targets = {};
        mesh.morph_default_weights = {};
      }
      mesh.uv_sets = AU_TRY(m_arena.keep(uvs));
      mesh.color_sets = AU_TRY(m_arena.keep(colors));
      mesh.bounds = bounds_of(mesh.positions);
      m_meshes.push_back(mesh);
      return {};
    }

    // A skeleton has its joints in the order of the nodes, so that a parent always comes before its children.
    auto SceneBuilder::add_skin(const Source &in, u32 skin) -> Result<void>
    {
      if (m_joints.get(skin))
        return {};
      const SkinRecord &from = in.document.skins[skin];
      if (from.joints.empty())
        return fail(broken(String::format("skin {} has no joints", skin)));
      if (from.joints.size() > 65535)
        return fail(make_error(EStatus::LimitExceeded, String::format("glTF: skin {} has too many joints", skin)));

      struct Place
      {
        u32 node{0};
        u32 joint{0};
      };

      Vec<Place> places;
      for (usize i = 0; i < from.joints.size(); ++i)
      {
        const u32 node = m_place[from.joints[i]];
        if (node == INVALID_INDEX)
          return fail(broken(String::format("a joint of skin {} is not in the scene", skin)));
        places.push_back(Place{node, static_cast<u32>(i)});
      }
      std::ranges::sort(places, [](const Place &a, const Place &b) -> bool {
        return a.node != b.node ? a.node < b.node : a.joint < b.joint;
      });

      Vec<glm::mat4> given;
      if (from.inverse_bind != INVALID_INDEX)
        given = to_mat4(AU_TRY(in.buffers.floats(from.inverse_bind, 16)));
      if (from.inverse_bind != INVALID_INDEX && given.size() < from.joints.size())
        return fail(broken(String::format("skin {} does not have a matrix for each joint", skin)));

      Joints joints;
      joints.skeleton = static_cast<u32>(m_skeletons.size());
      joints.new_index.resize(from.joints.size(), 0);
      HashMap<u32, u32> joint_at; // By node.
      Vec<u32> nodes;
      Vec<u32> parents;
      Vec<glm::mat4> inverse_bind;
      u32 root = places[0].node;
      for (usize i = 0; i < places.size(); ++i)
      {
        const Place place = places[i];
        joints.new_index[place.joint] = static_cast<u32>(i);
        nodes.push_back(place.node);
        inverse_bind.push_back(given.empty() ? math::IDENTITY : given[place.joint]);

        u32 parent = INVALID_INDEX;
        u32 above = m_parents[place.node];
        while (above != INVALID_INDEX && parent == INVALID_INDEX)
        {
          if (const auto joint = joint_at.get(above))
            parent = joint->get();
          above = m_parents[above];
        }
        parents.push_back(parent);
        joint_at.insert_or_assign(place.node, static_cast<u32>(i));

        // The nearest node above both. Parents have smaller numbers, so the larger one has to go up.
        u32 other = place.node;
        while (root != other && root != INVALID_INDEX && other != INVALID_INDEX)
        {
          if (root > other)
            root = m_parents[root];
          else
            other = m_parents[other];
        }
        if (other == INVALID_INDEX)
          root = INVALID_INDEX;
      }

      Skeleton skeleton{};
      skeleton.name = AU_TRY(m_arena.keep_text(from.name));
      skeleton.metadata = AU_TRY(metadata_of(from.extras));
      skeleton.root_node = root;
      skeleton.joint_nodes = AU_TRY(m_arena.keep(nodes));
      skeleton.joint_parents = AU_TRY(m_arena.keep(parents));
      skeleton.inverse_bind = AU_TRY(m_arena.keep(inverse_bind));
      m_skeletons.push_back(skeleton);
      m_joints.insert_or_assign(skin, std::move(joints));
      return {};
    }

    auto SceneBuilder::add_weights(const Source &in, const Primitive &from, u32 skin, Mesh AU_IN(arena) & mesh,
                                   Context &context) -> Result<void>
    {
      Vec<Vec<u32>> joints;
      Vec<Vec<f32>> weights;
      for (u32 set = 0; set < 2; ++set)
      {
        const u32 joint_accessor = find(from.attributes, EAttribute::Joints, set);
        const u32 weight_accessor = find(from.attributes, EAttribute::Weights, set);
        if (joint_accessor == INVALID_INDEX || weight_accessor == INVALID_INDEX)
          break;
        joints.push_back(AU_TRY(in.buffers.integers(joint_accessor, 4)));
        weights.push_back(AU_TRY(in.buffers.floats(weight_accessor, 4)));
      }
      if (joints.empty())
        return {};
      if (find(from.attributes, EAttribute::Joints, 2) != INVALID_INDEX)
        context.warn(String("glTF: a mesh has more than 8 joints for a vertex, and only the first 8 are used"));

      const auto found = m_joints.get(skin);
      if (!found)
        return {};
      const Joints &numbering = found->get();
      u64 without = 0;
      for (usize v = 0; v < mesh.vertex_count; ++v)
      {
        f64 sum = 0.0;
        for (usize set = 0; set < joints.size(); ++set)
          for (usize c = 0; c < 4; ++c)
          {
            f32 &weight = weights[set][v * 4 + c];
            u32 &joint = joints[set][v * 4 + c];
            if (!(weight > 0.0f) || !std::isfinite(weight))
            {
              weight = 0.0f;
              joint = 0;
              continue;
            }
            if (joint >= numbering.new_index.size())
              return fail(broken(String::format("a vertex refers to a joint that skin {} does not have", skin)));
            joint = numbering.new_index[joint];
            sum += weight;
          }
        if (sum == 0.0)
        {
          ++without;
          weights[0][v * 4] = 1.0f;
          sum = 1.0;
        }
        for (Vec<f32> &set : weights)
          for (usize c = 0; c < 4; ++c)
            set[v * 4 + c] = static_cast<f32>(set[v * 4 + c] / sum);
      }
      if (without != 0)
        context.warn(String::format("glTF: {} vertices have no weights, so they follow the first joint", without));

      Vec<SkinInfluences> sets;
      for (usize set = 0; set < joints.size(); ++set)
      {
        Vec<glm::u16vec4> packed;
        for (usize i = 0; i + 3 < joints[set].size(); i += 4)
        {
          glm::u16vec4 four{};
          four.x = static_cast<u16>(joints[set][i]);
          four.y = static_cast<u16>(joints[set][i + 1]);
          four.z = static_cast<u16>(joints[set][i + 2]);
          four.w = static_cast<u16>(joints[set][i + 3]);
          packed.push_back(four);
        }
        SkinInfluences influences{};
        influences.joints = AU_TRY(m_arena.keep(packed));
        influences.weights = AU_TRY(m_arena.keep(to_vec4(weights[set], 4)));
        sets.push_back(influences);
      }
      mesh.skin = AU_TRY(m_arena.keep(sets));
      mesh.skeleton = numbering.skeleton;
      return {};
    }

    auto SceneBuilder::add_morph_targets(const Source &in, u32 node, const Primitive &from, Mesh AU_IN(arena) & mesh,
                                         Context &context) -> Result<void>
    {
      if (from.targets.empty())
        return {};
      const NodeRecord &owner = in.document.nodes[node];
      const MeshRecord &record = in.document.meshes[owner.mesh];
      Vec<MorphTarget> targets;
      Vec<f32> weights;
      bool has_others = false;
      for (usize i = 0; i < from.targets.size(); ++i)
      {
        const Vec<Attribute> &attributes = from.targets[i];
        for (const Attribute &attribute : attributes)
        {
          if (in.document.accessors[attribute.accessor].count != mesh.vertex_count)
            return fail(broken(String::format("a morph target of mesh {} has the wrong length", owner.mesh)));
          has_others = has_others || (attribute.kind != EAttribute::Position && attribute.kind != EAttribute::Normal &&
                                      attribute.kind != EAttribute::Tangent);
        }
        MorphTarget target{};
        if (i < record.target_names.size())
          target.name = AU_TRY(m_arena.keep_text(record.target_names[i]));
        if (const u32 position = find(attributes, EAttribute::Position, 0); position != INVALID_INDEX)
          target.position_deltas = AU_TRY(vectors3(in, position));
        if (const u32 normal = find(attributes, EAttribute::Normal, 0); normal != INVALID_INDEX)
          target.normal_deltas = AU_TRY(vectors3(in, normal));
        if (const u32 tangent = find(attributes, EAttribute::Tangent, 0); tangent != INVALID_INDEX)
          target.tangent_deltas = AU_TRY(vectors3(in, tangent));
        targets.push_back(target);

        const Vec<f32> &given = owner.weights.empty() ? record.weights : owner.weights;
        weights.push_back(i < given.size() ? given[i] : 0.0f);
      }
      if (has_others)
        context.warn(String("glTF: morph targets only change positions, normals and tangents here"));
      mesh.morph_targets = AU_TRY(m_arena.keep(targets));
      mesh.morph_default_weights = AU_TRY(m_arena.keep(weights));
      return {};
    }

    auto SceneBuilder::add_custom(const Source &in, const Primitive &from, Mesh AU_IN(arena) & mesh, Context &context)
        -> Result<void>
    {
      Vec<CustomAttribute> all;
      for (const Attribute &attribute : from.attributes)
      {
        if (attribute.kind == EAttribute::Unknown)
          context.warn(String::format("glTF: the attribute '{}' is not known, so it is left out",
                                      StringView(attribute.name).substr(0, 60)));
        if (attribute.kind != EAttribute::Custom)
          continue;
        const Accessor &accessor = in.document.accessors[attribute.accessor];
        if (accessor.components > 4)
        {
          context.warn(String::format("glTF: the attribute '{}' is a matrix, so it is left out",
                                      StringView(attribute.name).substr(0, 60)));
          continue;
        }
        CustomAttribute custom{};
        custom.name = AU_TRY(m_arena.keep_text(attribute.name));
        custom.components = accessor.components;
        // As f32, whatever the file has: all of its types fit, only a u32 may lose its last digits.
        custom.type = accessor.component == EComponent::U32 ? EScalarType::U32 : EScalarType::F32;
        Vec<u8> bytes;
        const auto add = [&bytes](u32 bits) -> void {
          for (u32 shift = 0; shift < 32; shift += 8)
            bytes.push_back(static_cast<u8>(bits >> shift & 0xFF));
        };
        if (custom.type == EScalarType::U32)
          for (const u32 x : AU_TRY(in.buffers.integers(attribute.accessor, accessor.components)))
            add(x);
        else
          for (const f32 x : AU_TRY(in.buffers.floats(attribute.accessor, accessor.components)))
            add(std::bit_cast<u32>(x));
        custom.bytes = AU_TRY(m_arena.keep_bytes(bytes));
        all.push_back(custom);
      }
      mesh.custom = AU_TRY(m_arena.keep(all));
      return {};
    }

    auto SceneBuilder::add_clip(const Source &in, const AnimationRecord &from, Context &context) -> Result<void>
    {
      AnimationClip clip{};
      clip.name = AU_TRY(m_arena.keep_text(from.name));
      clip.metadata = AU_TRY(metadata_of(from.extras));
      Vec<Channel> channels;
      for (const ChannelRecord &record : from.channels)
      {
        const u32 node = record.node == INVALID_INDEX ? INVALID_INDEX : m_place[record.node];
        if (node == INVALID_INDEX)
          continue; // It moves something that isn't in this scene.
        u32 width = record.path == EChannelPath::Rotation ? 4 : 3;
        if (record.path == EChannelPath::MorphWeights)
        {
          const Span<const u32> meshes = m_nodes[node].meshes;
          width = meshes.empty() ? 0 : static_cast<u32>(m_meshes[meshes[0]].morph_targets.size());
          if (width == 0)
          {
            context.warn(String::format("glTF: '{}' animates morph targets that are not there", from.name));
            continue;
          }
        }
        else if (has_flag(m_nodes[node].flags, ENodeFlags::NonTrs))
        {
          context.warn(String::format("glTF: '{}' animates a node whose matrix has shear", from.name));
          continue;
        }
        Channel channel = AU_TRY(make_channel(in, record, width, context));
        channel.node = node;
        if (channel.times.empty())
          continue;
        clip.duration = std::max(clip.duration, channel.times[channel.times.size() - 1]);
        channels.push_back(channel);
      }
      clip.channels = AU_TRY(m_arena.keep(channels));
      m_clips.push_back(clip);
      return {};
    }

    auto SceneBuilder::make_channel(const Source &in, const ChannelRecord &from, u32 width, Context &context)
        -> Result<Channel AU_IN(arena)>
    {
      const bool is_cubic = from.interpolation == EInterpolation::CubicSpline;
      const Vec<f32> given_times = AU_TRY(in.buffers.floats(from.input, 1));
      const u32 components = from.path == EChannelPath::MorphWeights ? 1 : width;
      const Vec<f32> given = AU_TRY(in.buffers.floats(from.output, components));
      const usize parts = is_cubic ? 3 : 1; // The tangent before a key, its value, and the tangent after it.
      if (given.size() != given_times.size() * width * parts)
        return fail(broken("an animation does not have a value for each key"));

      Vec<f32> times;
      Vec<f32> values;
      Vec<f32> before;
      Vec<f32> after;
      for (usize key = 0; key < given_times.size(); ++key)
      {
        // A key at the same time as the one before it can't be seen.
        const f32 time = given_times[key];
        if (!std::isfinite(time) || (!times.empty() && !(time > times[times.size() - 1])))
          continue;
        times.push_back(time);
        const usize start = key * width * parts;
        const usize value = start + (is_cubic ? width : 0);
        f32 sign = 1.0f;
        if (from.path == EChannelPath::Rotation)
        {
          const glm::quat q = unit_quat(math::vec4(given[value], given[value + 1], given[value + 2], given[value + 3]));
          // q and -q are the same rotation, and the one that is closer to the last key gives the shorter way.
          if (const usize last = values.size(); last >= 4)
            if (values[last - 4] * q.x + values[last - 3] * q.y + values[last - 2] * q.z + values[last - 1] * q.w < 0)
              sign = -1.0f;
          values.push_back(q.x * sign);
          values.push_back(q.y * sign);
          values.push_back(q.z * sign);
          values.push_back(q.w * sign);
        }
        else
          for (usize c = 0; c < width; ++c)
            values.push_back(given[value + c]);
        if (is_cubic)
          for (usize c = 0; c < width; ++c)
          {
            before.push_back(given[start + c] * sign);
            after.push_back(given[start + usize{width} * 2 + c] * sign);
          }
      }
      if (times.size() != given_times.size())
        context.warn(String::format("glTF: {} keys of an animation do not come after the one before them, so they are "
                                    "left out",
                                    u64{given_times.size() - times.size()}));
      Channel channel{};
      channel.path = from.path;
      channel.interpolation = from.interpolation;
      channel.width = width;
      channel.times = AU_TRY(m_arena.keep(times));
      channel.values = AU_TRY(m_arena.keep(values));
      channel.in_tangents = AU_TRY(m_arena.keep(before));
      channel.out_tangents = AU_TRY(m_arena.keep(after));
      return channel;
    }

    auto SceneBuilder::build(const Source &in, const ImportOptions &options, Context &context)
        -> Result<SceneData AU_IN(arena)>
    {
      const Document &document = in.document;
      AU_TRY_DISCARD(order_nodes(in, options));
      AU_TRY_DISCARD(add_images(in, context));
      AU_TRY_DISCARD(add_materials(in));
      AU_TRY_DISCARD(add_cameras_and_lights(in));
      for (u32 i = 0; i < m_order.size(); ++i)
        AU_TRY_DISCARD(add_node(in, i, context));
      for (const AnimationRecord &animation : document.animations)
        AU_TRY_DISCARD(add_clip(in, animation, context));
      if (m_materials.empty())
      {
        Material material{};
        material.name = "default";
        m_materials.push_back(material);
      }

      SceneData scene{};
      scene.info.source_format = document.is_binary ? EFormat::Glb : EFormat::Gltf;
      scene.info.format_version = AU_TRY(m_arena.keep_text(document.version));
      scene.info.generator = AU_TRY(m_arena.keep_text(document.generator));
      scene.info.copyright = AU_TRY(m_arena.keep_text(document.copyright));
      scene.info.source_up_axis = EUpAxis::PositiveY;
      scene.info.source_handedness = EHandedness::Right;
      scene.scene_metadata = AU_TRY(metadata_of(document.extras));
      scene.nodes = AU_TRY(m_arena.keep(m_nodes));
      scene.root_nodes = AU_TRY(m_arena.keep(m_roots));
      scene.meshes = AU_TRY(m_arena.keep(m_meshes));
      scene.materials = AU_TRY(m_arena.keep(m_materials));
      scene.textures = AU_TRY(m_arena.keep(m_textures));
      scene.images = AU_TRY(m_arena.keep(m_images));
      scene.skeletons = AU_TRY(m_arena.keep(m_skeletons));
      scene.clips = AU_TRY(m_arena.keep(m_clips));
      scene.cameras = AU_TRY(m_arena.keep(m_cameras));
      scene.lights = AU_TRY(m_arena.keep(m_lights));
      scene.metadata = AU_TRY(m_arena.keep(m_metadata));
      return scene;
    }
  } // namespace

  auto import_gltf(const Arena &AU_IN(arena) arena, Span<const u8> bytes, const ImportOptions &options,
                   Context &context) -> Result<SceneData AU_IN(arena)>
  {
    const Document document = AU_TRY(parse(bytes, options.limits.max_arena_bytes));
    for (const String &extension : document.extensions_required)
      if (!is_supported(extension))
        return fail(make_error(EStatus::Unsupported, String::format("glTF: the file needs the extension '{}'",
                                                                    StringView(extension).substr(0, 100))));
    for (const String &extension : document.extensions_used)
      if (!is_supported(extension))
        context.warn(String::format("glTF: the extension '{}' is not supported, so what it adds is left out",
                                    StringView(extension).substr(0, 100)));
    const Vec<Option<Vec<u8>>> loaded = load_buffers(document, options, context);
    const Buffers buffers(document, bytes, loaded, options.limits);
    const Source source{document, buffers, options.limits};
    SceneBuilder builder(arena);
    return builder.build(source, options, context);
  }
} // namespace impw::internal
