// Impaws: Modern Asset Importer Library
//
// Copyright (C) 2026 I-A-S (ias@iasoft.dev)
// Copyright (C) 2026 IASoft (PVT) LTD (contact@iasoft.dev)
//
// This source code is licensed under the Apache License, Version 2.0.
// A copy of this license is included in the LICENSE file at the root of this project,
// and is also available at <https://www.apache.org/licenses/LICENSE-2.0>.

#include <auxid/macros.hpp>

#include <array>
#include <cmath>
#include <cstring>
#include <initializer_list>
#include <utility>

import auxid;
import auxid.test;
import impaws;

using namespace au;

namespace
{
  /** @brief Gives a scene its only image, whatever its path is. */
  class OneFile final : public impaws::Host
  {
public:
    explicit OneFile(Option<Vec<u8>> file) : m_file(std::move(file))
    {
    }

    [[nodiscard]] auto read_file(StringView, u64 max_bytes) -> Result<Option<Vec<u8>>> override
    {
      if (!m_file || m_file->size() > max_bytes)
        return Option<Vec<u8>>(nullopt);
      return Option<Vec<u8>>(Vec<u8>(*m_file));
    }

private:
    Option<Vec<u8>> m_file;
  };

  struct Outcome
  {
    impaws::DecodedImage image{};
    impaws::Status status{impaws::Status::Ok};
    usize messages{0};
  };

  auto decode(Option<Vec<u8>> file, const impaws::DecodeOptions &options = {}, u32 index = 0) -> Outcome
  {
    Outcome out;
    const String text(R"({"asset": {"version": "2.0"}, "images": [{"uri": "picture"}]})");
    const auto scene = impaws::Scene::parse(text.as_bytes(), "gltf");
    if (scene.is_err())
    {
      out.status = impaws::Status::ValidationFailed;
      return out;
    }
    OneFile host(std::move(file));
    impaws::Report report;
    auto result = scene->decode_image(index, options, report, host);
    out.messages = report.entries().size();
    if (result.is_ok())
      out.image = std::move(*result);
    else
      out.status = result.unwrap_err().status();
    return out;
  }

  auto read(StringView folder, StringView name) -> Vec<u8>
  {
    Vec<u8> out;
    const auto file = filesystem::read_file(String::format("{}/{}", folder, name));
    if (file.is_ok())
      for (const char c : StringView(*file))
        out.push_back(static_cast<u8>(c));
    return out;
  }

  auto part(const Vec<u8> &bytes, usize size) -> Vec<u8>
  {
    Vec<u8> out;
    for (usize i = 0; i < size && i < bytes.size(); ++i)
      out.push_back(bytes[i]);
    return out;
  }

  // FNV-1a.
  auto hash_of(const Vec<u8> &bytes) -> u64
  {
    u64 hash = 0xCBF29CE484222325u;
    for (const u8 byte : bytes)
      hash = (hash ^ byte) * 0x100000001B3u;
    return hash;
  }

  template<typename T> auto numbers(const Vec<u8> &bytes) -> Vec<T>
  {
    Vec<T> out;
    out.resize(bytes.size() / sizeof(T));
    // SAFETY: the list has room for as many bytes.
    AU_UNSAFE std::memcpy(out.data(), bytes.data(), out.size() * sizeof(T));
    return out;
  }

  auto put(Vec<u8> &out, usize at, u32 value) -> void
  {
    for (usize i = 0; i < 4; ++i)
      out[at + i] = static_cast<u8>(value >> (8 * i));
  }

  /** @brief A DDS file with a number of DXGI_FORMAT, or with one of the older codes. */
  auto dds(u32 format, StringView code, u32 width, u32 height, std::initializer_list<u8> pixels) -> Vec<u8>
  {
    Vec<u8> out;
    out.resize(code.empty() ? 148 : 128);
    put(out, 0, 0x20534444);
    put(out, 4, 124);
    put(out, 12, height);
    put(out, 16, width);
    put(out, 76, 32);
    put(out, 80, 4);
    const StringView used = code.empty() ? StringView("DX10") : code;
    for (usize i = 0; i < 4; ++i)
      out[84 + i] = static_cast<u8>(used[i]);
    if (code.empty())
      put(out, 128, format);
    for (const u8 byte : pixels)
      out.push_back(byte);
    return out;
  }

  class ImageBlock final : public test::Block
  {
public:
    [[nodiscard]] auto get_name() const -> const char * override
    {
      return "Images";
    }

    auto declare_tests() -> void override
    {
      add_test("two_formats_agree", [this]() -> bool { return two_formats_agree(); });
      add_test("numbers_of_all_sizes", [this]() -> bool { return numbers_of_all_sizes(); });
      add_test("other_sizes", [this]() -> bool { return other_sizes(); });
      add_test("ktx2", [this]() -> bool { return ktx2(); });
      add_test("blocks", [this]() -> bool { return blocks(); });
      add_test("refused", [this]() -> bool { return refused(); });
      add_test("damaged", [this]() -> bool { return damaged(); });
    }

private:
    auto eq(u64 value, u64 expected, StringView what) -> bool
    {
      const String text = String::format("{}: {}, not {}", what, value, expected);
      return check(value == expected, text.c_str());
    }

    auto is_refused(const Outcome &out, impaws::Status status, StringView what) -> bool
    {
      const String text = String::format("{}, with one message", what);
      return check(out.status == status && out.messages == 1, text.c_str());
    }

    auto is_like_the_reference(StringView name, u64 hash) -> bool
    {
      const Outcome out = decode(read(IMPAWS_TEST_IMAGES, name));
      return check(out.image.width == 35 && out.image.height == 22, "35 x 22") &&
             eq(hash_of(out.image.pixels), hash, name);
    }

    auto two_formats_agree() -> bool
    {
      bool ok = true;
      for (const StringView name : {"bricks-color", "bricks-dither", "bricks-gray", "harvesters", "hat",
                                    "hibiscus.primitive", "hibiscus.regular"})
      {
        const Outcome png = decode(read(IMPAWS_IMAGES, String::format("{}.png", name)));
        const Outcome webp = decode(read(IMPAWS_IMAGES, String::format("{}.lossless.webp", name)));
        const String what(name);
        ok &= check(png.status == impaws::Status::Ok && webp.status == impaws::Status::Ok, what.c_str());
        ok &= check(png.image.width > 1 && png.image.pixels.size() == usize{png.image.width} * png.image.height * 4,
                    "it has all of its pixels");
        ok &= check(png.image.width == webp.image.width && png.image.pixels == webp.image.pixels, "the same picture");

        if (name == "bricks-dither")
          continue; // There is no JPEG of it.
        const Outcome jpeg = decode(read(IMPAWS_IMAGES, String::format("{}.jpeg", name)));
        ok &= check(jpeg.image.pixels.size() == png.image.pixels.size(), "as a JPEG it has the same size");
        u64 far = 0;
        for (usize i = 0; i < jpeg.image.pixels.size() && i < png.image.pixels.size(); ++i)
          far += static_cast<u64>(std::abs(jpeg.image.pixels[i] - png.image.pixels[i]));
        ok &= check(far < png.image.pixels.size() * 12, "and nearly the same colors");
      }
      return ok;
    }

    auto numbers_of_all_sizes() -> bool
    {
      bool ok = true;
      const Vec<u8> file = read(IMPAWS_IMAGES, "hibiscus.regular.png");
      impaws::DecodeOptions options;
      const Outcome bytes = decode(Vec<u8>(file));
      options.format = impaws::PixelFormat::Rgba16;
      const Outcome words = decode(Vec<u8>(file), options);
      options.format = impaws::PixelFormat::Rgba32F;
      const Outcome floats = decode(Vec<u8>(file), options);
      ok &= check(words.image.format == impaws::PixelFormat::Rgba16 &&
                      floats.image.format == impaws::PixelFormat::Rgba32F,
                  "the formats");
      const Vec<u16> two = numbers<u16>(words.image.pixels);
      const Vec<f32> four = numbers<f32>(floats.image.pixels);
      const usize count = bytes.image.pixels.size();
      ok &= check(count != 0 && two.size() == count && four.size() == count, "as many numbers");
      if (two.size() != count || four.size() != count)
        return false;
      bool is_same = true;
      for (usize i = 0; i < count; ++i)
      {
        is_same &= std::abs(two[i] / 257.0f - static_cast<f32>(bytes.image.pixels[i])) <= 1.0f;
        is_same &= std::abs(four[i] * 255.0f - static_cast<f32>(bytes.image.pixels[i])) <= 1.0f;
      }
      return check(is_same, "the same colors") && ok;
    }

    auto other_sizes() -> bool
    {
      bool ok = true;
      const Vec<u8> file = read(IMPAWS_IMAGES, "bricks-color.png");
      impaws::DecodeOptions options;
      options.resize_width = 40;
      options.resize_height = 30;
      const Outcome small = decode(Vec<u8>(file), options);
      ok &= check(small.image.width == 40 && small.image.height == 30 && small.image.pixels.size() == 4800, "smaller");
      options.resize_height = 0;
      const Outcome narrow = decode(Vec<u8>(file), options);
      ok &= check(narrow.image.width == 40 && narrow.image.height == decode(Vec<u8>(file)).image.height, "narrower");

      // One color stays that color.
      options.resize_height = 9;
      const Outcome red = decode(dds(0, "DXT1", 4, 4, {0, 0xF8, 0, 0xF8, 0, 0, 0, 0}), options);
      ok &= check(red.image.pixels.size() == 40 * 9 * 4, "larger");
      for (usize i = 0; i < red.image.pixels.size(); ++i)
        ok &= red.image.pixels[i] == (i % 4 == 0 || i % 4 == 3 ? 255 : 0);
      return check(ok, "and still red");
    }

    // The colors are those of the decoder of Basis Universal.
    auto ktx2() -> bool
    {
      bool ok = true;
      ok &= is_like_the_reference("etc1s.ktx2", 0xDB8D9965DCD09EF6u);
      ok &= is_like_the_reference("etc1s-alpha.ktx2", 0xDC7317C759C9C717u);
      ok &= is_like_the_reference("uastc.ktx2", 0xD96E676C5649C985u);
      ok &= is_like_the_reference("uastc-zstd.ktx2", 0x4EF7B50333036863u);
      return ok;
    }

    auto blocks() -> bool
    {
      bool ok = true;
      // Red and blue, and two colors between them. The first row has all four.
      const Outcome bc1 = decode(dds(71, "", 4, 4, {0x00, 0xF8, 0x1F, 0x00, 0xE4, 0, 0, 0}));
      const std::array<u8, 16> row{255, 0, 0, 255, 0, 0, 255, 255, 170, 0, 85, 255, 85, 0, 170, 255};
      ok &= check(bc1.image.pixels.size() == 64, "BC1");
      for (usize i = 0; i < row.size() && i < bc1.image.pixels.size(); ++i)
        ok &= eq(bc1.image.pixels[i], row[i], "the first row");

      // With the lower color first there are only three, and nothing.
      const Outcome three = decode(dds(0, "DXT1", 2, 1, {0x1F, 0, 0, 0xF8, 0xE, 0, 0, 0}));
      ok &= check(three.image.pixels == Vec<u8>({128, 0, 128, 255, 0, 0, 0, 0}), "BC1 with holes");

      const Outcome bc4 = decode(dds(80, "", 1, 1, {200, 100, 0, 0, 0, 0, 0, 0}));
      ok &= check(bc4.image.pixels == Vec<u8>({200, 0, 0, 255}), "BC4");
      const Outcome bc5 = decode(dds(0, "ATI2", 1, 1, {200, 100, 0, 0, 0, 0, 0, 0, 7, 9, 1, 0, 0, 0, 0, 0}));
      ok &= check(bc5.image.pixels == Vec<u8>({200, 9, 0, 255}), "BC5");

      const Outcome plain = decode(dds(87, "", 1, 2, {1, 2, 3, 4, 5, 6, 7, 8}));
      ok &= check(plain.image.pixels == Vec<u8>({3, 2, 1, 4, 7, 6, 5, 8}), "blue first");
      impaws::DecodeOptions options;
      options.format = impaws::PixelFormat::Rgba32F;
      const Outcome half = decode(dds(10, "", 1, 1, {0, 0x3C, 0, 0xC0, 0, 0x44, 0, 0x38}), options);
      ok &= check(numbers<f32>(half.image.pixels) == Vec<f32>({1.0f, -2.0f, 4.0f, 0.5f}), "floats keep their range");
      return ok;
    }

    auto refused() -> bool
    {
      bool ok = true;
      const Vec<u8> file = read(IMPAWS_IMAGES, "bricks-color.png");
      ok &= is_refused(decode(Vec<u8>(file), {}, 1), impaws::Status::InvalidArgument, "there is only one image");
      const Outcome missing = decode(nullopt);
      ok &= check(missing.status == impaws::Status::IoError && missing.messages == 2, "a missing file, and the reason");
      ok &= is_refused(decode(Vec<u8>()), impaws::Status::Unsupported, "an empty file");
      ok &= is_refused(decode(Vec<u8>({'G', 'I', 'F', '8', '9', 'a'})), impaws::Status::Unsupported, "a GIF");
      ok &= is_refused(decode(part(file, file.size() / 2)), impaws::Status::ParseError, "half of a file");
      impaws::DecodeOptions options;
      options.limits.max_texture_dimension = 100;
      ok &= is_refused(decode(Vec<u8>(file), options), impaws::Status::LimitExceeded, "too wide");
      options.limits.max_texture_dimension = 1000;
      options.resize_width = 1001;
      ok &= is_refused(decode(Vec<u8>(file), options), impaws::Status::LimitExceeded, "made too wide");
      options = {};
      options.format = static_cast<impaws::PixelFormat>(77);
      ok &= is_refused(decode(Vec<u8>(file), options), impaws::Status::InvalidArgument, "no such format");
      // It claims more pixels than any computer has room for.
      ok &=
          check(decode(dds(98, "", 0xFFFFFFFF, 0xFFFFFFFF, {0})).status == impaws::Status::LimitExceeded, "too large");
      ok &= check(decode(dds(98, "", 8, 8, {0})).status == impaws::Status::ParseError, "too few blocks");
      return ok;
    }

    // Nothing that is wrong in a file ends the program.
    auto damaged() -> bool
    {
      bool ok = true;
      for (const StringView name : {"etc1s-alpha.ktx2", "uastc.ktx2", "uastc-zstd.ktx2"})
      {
        const Vec<u8> file = read(IMPAWS_TEST_IMAGES, name);
        ok &= check(!file.empty(), "the file");
        for (usize i = 0; i < file.size(); ++i)
        {
          ok &= decode(part(file, i)).status != impaws::Status::Ok;
          for (const u8 change : {u8{1}, u8{0x80}, u8{0xFF}})
          {
            Vec<u8> other(file);
            other[i] ^= change;
            const Outcome out = decode(std::move(other));
            ok &= out.status != impaws::Status::Ok ||
                  out.image.pixels.size() == usize{out.image.width} * out.image.height * 4;
          }
        }
      }
      return check(ok, "a part of a file is never an image");
    }
  };

  // SAFETY: only adds to a list that is made when it is first used, so the order of globals does not matter.
  AU_UNSAFE const test::AutoRegister<ImageBlock> _registered;
} // namespace
