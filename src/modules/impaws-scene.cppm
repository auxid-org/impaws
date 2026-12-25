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
#include <cstring>
#include <new>
#include <type_traits>
#include <utility>

/**
 * @file impaws-scene.cppm
 * @brief The Scene, and the arena that all of its data is in (namespace impw).
 * @module impaws.scene
 */

export module impaws.scene;

import auxid;
import iamath;
import impaws.definitions;

AU_PROFILE(trusted,
           "the memory of a scene: what the arena hands out stays where it is until the arena goes, and a Scene "
           "never lets go of its arena before its data");

namespace impw
{
  using namespace au;

  /** @brief An error whose code is an EStatus. */
  export [[nodiscard]] auto make_error(EStatus status, String message) -> Error
  {
    return Error(ErrorDomain::App, static_cast<i32>(status), std::move(message));
  }

  /**
   * @brief The number of bytes of the UTF-8 character that @p text starts with, or 0 if there is none.
   *
   * Refuses what the standard refuses: characters that are longer than needed, surrogates, and above U+10FFFF.
   */
  export constexpr auto utf8_length(StringView text) -> usize
  {
    AU_EXAMPLE(utf8_length("a") == 1);
    AU_EXAMPLE(utf8_length("\xC3\xA9t") == 2);
    AU_EXAMPLE(utf8_length("\xF0\x9F\x98\x82") == 4);
    AU_EXAMPLE(utf8_length("\xE9t\xE9") == 0);    // Latin-1
    AU_EXAMPLE(utf8_length("\xC0\x80") == 0);     // Longer than needed.
    AU_EXAMPLE(utf8_length("\xED\xA0\x80") == 0); // A surrogate.
    AU_EXAMPLE(utf8_length("\xE2\x82") == 0);     // Cut off.
    if (text.empty())
      return 0;
    const auto byte = [text](usize i) -> u32 { return static_cast<u8>(text[i]); };
    const u32 first = byte(0);
    if (first < 0x80u)
      return 1;
    const usize length = first < 0xC2u ? 0 : first < 0xE0u ? 2 : first < 0xF0u ? 3 : first < 0xF5u ? 4 : 0;
    if (length == 0 || text.size() < length)
      return 0;
    for (usize i = 1; i < length; ++i)
      if ((byte(i) & 0xC0u) != 0x80u)
        return 0;
    const u32 second = byte(1);
    const bool is_wrong = (first == 0xE0u && second < 0xA0u) || (first == 0xEDu && second >= 0xA0u) ||
                          (first == 0xF0u && second < 0x90u) || (first == 0xF4u && second >= 0x90u);
    return is_wrong ? 0 : length;
  }

  /** @brief @p text with U+FFFD in place of each byte that is not UTF-8. */
  export [[nodiscard]] auto as_utf8(StringView text) -> String
  {
    String out;
    for (usize i = 0; i < text.size();)
    {
      const usize length = utf8_length(text.substr(i));
      out += length == 0 ? StringView("\xEF\xBF\xBD") : text.substr(i, length);
      i += std::max<usize>(length, 1);
    }
    return out;
  }

  /**
   * @brief Memory for everything that a scene holds. What it hands out stays where it is until the arena goes.
   *
   * Not for several threads at once.
   */
  export class AU_TRUSTED("owns its blocks, and nothing in one changes after it was handed out") Arena
  {
public:
    /** @param max_bytes The arena never takes more than this. */
    explicit Arena(u64 max_bytes) : m_max_bytes(max_bytes)
    {
    }

    Arena(const Arena &) = delete;
    auto operator=(const Arena &) -> Arena & = delete;

    ~Arena()
    {
      Block *block = m_blocks.last;
      while (block != nullptr)
      {
        Block *next = block->next;
        memory::HeapAllocator{}.free(block, block->size, ALIGNMENT);
        block = next;
      }
    }

    /** @brief A copy of @p values in the arena. Fails with OutOfMemory or LimitExceeded. */
    template<typename T>
      requires(std::is_trivially_copyable_v<T> && std::is_trivially_destructible_v<T> && alignof(T) <= 16)
    [[nodiscard]] auto keep(const Vec<T> &values) const -> Result<Span<const T>>
    {
      if (values.empty())
        return Span<const T>();
      if (values.size() > static_cast<usize>(-1) / sizeof(T))
        return fail(make_error(EStatus::LimitExceeded, String("the scene is too large")));
      void *memory = AU_TRY(take(values.size() * sizeof(T), alignof(T)));
      std::memcpy(memory, values.data(), values.size() * sizeof(T));
      return Span<const T>(static_cast<const T *>(memory), values.size());
    }

    /** @brief A copy of @p bytes in the arena that numbers of any size can be read from. Fails as keep() does. */
    [[nodiscard]] auto keep_bytes(const Vec<u8> &bytes) const -> Result<Span<const u8>>
    {
      if (bytes.empty())
        return Span<const u8>();
      void *memory = AU_TRY(take(bytes.size(), ALIGNMENT));
      std::memcpy(memory, bytes.data(), bytes.size());
      return Span<const u8>(static_cast<const u8 *>(memory), bytes.size());
    }

    /**
     * @brief A copy of @p text in the arena, with a NUL after its end. Fails as keep() does.
     *
     * Always UTF-8, as the scene promises: old programs write names in the character set of their computer.
     */
    [[nodiscard]] auto keep_text(StringView text) const -> Result<StringView>
    {
      usize valid = 0;
      while (const usize length = utf8_length(text.substr(valid)))
        valid += length;
      if (valid != text.size())
        return keep_text(as_utf8(text));
      char *memory = static_cast<char *>(AU_TRY(take(text.size() + 1, 1)));
      if (!text.empty())
        std::memcpy(memory, text.data(), text.size());
      memory[text.size()] = '\0';
      return StringView(memory, text.size());
    }

private:
    static constexpr usize ALIGNMENT = 16;
    static constexpr usize BLOCK_SIZE = usize{64} << 10;

    struct AU_TRUSTED("the arena owns the next one too") alignas(ALIGNMENT) Block
    {
      Block *next;
      usize size; ///< With this header.
    };

    /** @brief All blocks of an arena, which frees them. */
    struct AU_TRUSTED("the arena owns the blocks") Blocks
    {
      Block *last{nullptr}; ///< The one that still has room.
    };

    auto take(usize size, usize align) const -> Result<void *>
    {
      // m_used is at most the size of a block that exists, so this can't overflow.
      const usize start = (m_used + (align - 1)) & ~(align - 1);
      if (m_blocks.last != nullptr && start <= m_blocks.last->size && size <= m_blocks.last->size - start)
      {
        m_used = start + size;
        return static_cast<void *>(reinterpret_cast<u8 *>(m_blocks.last) + start);
      }

      // A large piece gets a block of its own size.
      const usize least = BLOCK_SIZE - sizeof(Block);
      const usize room = size > least ? size : least;
      if (room > static_cast<usize>(-1) - sizeof(Block) || room + sizeof(Block) > m_max_bytes - m_total)
        return fail(make_error(EStatus::LimitExceeded,
                               String::format("the scene needs more than the {} bytes it may take", m_max_bytes)));
      const usize whole = room + sizeof(Block);
      void *memory = memory::HeapAllocator::try_alloc(whole, ALIGNMENT);
      if (memory == nullptr)
        return fail(make_error(EStatus::OutOfMemory, String::format("no memory for {} bytes", u64{whole})));
      m_blocks.last = ::new (memory) Block{m_blocks.last, whole};
      m_total += whole;
      m_used = sizeof(Block) + size;
      return static_cast<void *>(static_cast<u8 *>(memory) + sizeof(Block));
    }

    u64 m_max_bytes;
    // Only one thread fills an arena, and nothing that it handed out changes when these do.
    mutable u64 m_total{0};
    mutable usize m_used{0};
    mutable Blocks m_blocks{};
  };

  /**
   * @brief An imported scene. Owns the arena that holds all of its data, and can't be changed.
   *
   * Move-only. Read the data through operator-> or data(); every span and string in it stays valid
   * until the Scene is destroyed. A Scene can be read from any number of threads at once.
   */
  export class AU_TRUSTED("owns the arena that its data is in, and only gives out references that end with it") Scene
  {
public:
    Scene() = default;

    /**
     * @brief The scene's data.
     * @return The data. Panics if the Scene is empty (default-constructed or moved from).
     */
    [[nodiscard]] auto data() const -> const SceneData &
    {
      if (m_data == nullptr)
        panic("impw::Scene::data() called on an empty Scene");
      return *m_data;
    }

    /** @brief Same as data(). */
    [[nodiscard]] auto operator*() const -> const SceneData &
    {
      return data();
    }

    /** @brief Same as &data(). */
    [[nodiscard]] auto operator->() const -> const SceneData *
    {
      return &data();
    }

    /** @brief True if the Scene holds data. */
    [[nodiscard]] auto is_valid() const -> bool
    {
      return m_data != nullptr;
    }

private:
    // The arena comes first, so that it goes last.
    Arc<Arena> m_arena{};
    Box<SceneData> m_data{};

    friend auto make_scene(const Arc<Arena> &arena, const SceneData &data) -> Scene;
  };

  /**
   * @brief Makes a Scene that keeps the arena alive.
   * @param arena The memory. Make it with make_arc<Arena>(max_bytes).
   * @param data The spans and strings in it are all in @p arena, or static.
   */
  export [[nodiscard]] auto make_scene(const Arc<Arena> &AU_IN(arena) arena, const SceneData AU_IN(arena) & data)
      -> Scene
  {
    Scene scene;
    scene.m_arena = arena;
    scene.m_data = make_box<SceneData>(data);
    return scene;
  }
} // namespace impw
