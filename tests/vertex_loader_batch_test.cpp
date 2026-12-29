// VertexLoaderBatch must produce exactly what VertexLoader does, whatever the format.

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "VideoCommon/CPMemory.h"
#include "VideoCommon/VertexLoader.h"
#include "VideoCommon/VertexLoaderBatch.h"
#include "VideoCommon/VertexLoaderManager.h"

namespace {

std::mt19937 random_engine{4711};

u32 Random(u32 limit) {
  return random_engine() % limit;
}

struct Caches {
  std::array<u32, 3> matrices = VertexLoaderManager::position_matrix_index_cache;
  std::array<std::array<float, 4>, 3> positions = VertexLoaderManager::position_cache;
  std::array<float, 4> normal = VertexLoaderManager::normal_cache;
  std::array<float, 4> tangent = VertexLoaderManager::tangent_cache;
  std::array<float, 4> binormal = VertexLoaderManager::binormal_cache;

  void Restore() const {
    VertexLoaderManager::position_matrix_index_cache = matrices;
    VertexLoaderManager::position_cache = positions;
    VertexLoaderManager::normal_cache = normal;
    VertexLoaderManager::tangent_cache = tangent;
    VertexLoaderManager::binormal_cache = binormal;
  }

  bool operator==(const Caches& other) const {
    // By bits, because the random data has NaNs.
    return std::memcmp(this, &other, sizeof(*this)) == 0;
  }
};

void FillFormat(TVtxDesc& desc, VAT& vat) {
  const auto present = [] { return static_cast<VertexComponentFormat>(1 + Random(3)); };
  const auto any = [] { return static_cast<VertexComponentFormat>(Random(4)); };
  const auto format = [] { return static_cast<ComponentFormat>(Random(8)); };

  desc.low.PosMatIdx = Random(2) != 0;
  for (u32 i = 0; i < 8; ++i)
    desc.low.TexMatIdx[i] = Random(4) == 0;
  desc.low.Position = present();
  desc.low.Normal = any();
  for (u32 i = 0; i < 2; ++i)
    desc.low.Color[i] = any();
  for (u32 i = 0; i < 8; ++i)
    desc.high.TexCoord[i] = Random(2) ? any() : VertexComponentFormat::NotPresent;

  // Other formats for texture coordinates are reported as errors.
  const auto valid = [&vat] {
    for (u32 i = 0; i < 8; ++i) {
      if (vat.GetTexFormat(i) > ComponentFormat::Float)
        return false;
    }
    return true;
  };
  do {
    vat.g0.Hex = random_engine();
    vat.g1.Hex = random_engine();
    vat.g2.Hex = random_engine();
  } while (!valid());
  vat.g0.PosFormat = format();
  vat.g0.NormalFormat = format();
  vat.g0.Color0Comp = static_cast<ColorFormat>(Random(6));
  vat.g0.Color1Comp = static_cast<ColorFormat>(Random(6));
}

}  // namespace

int main(int argc, char** argv) {
  // Every array has room for all indices with the largest stride.
  constexpr u32 LARGEST_STRIDE = 64;
  std::vector<u8> arrays(65536 * LARGEST_STRIDE + 64);
  for (u8& byte : arrays)
    byte = static_cast<u8>(random_engine());
  for (u32 i = 0; i < 12; ++i) {
    const auto array = static_cast<CPArray>(i);
    VertexLoaderManager::cached_arraybases[array] = arrays.data();
  }

  int skipping = 0;
  for (int round = 0; round < 6000; ++round) {
    TVtxDesc desc{};
    VAT vat{};
    FillFormat(desc, vat);
    for (u32 i = 0; i < 12; ++i)
      g_main_cp_state.array_strides[static_cast<CPArray>(i)] = Random(LARGEST_STRIDE + 1);

    VertexLoader expected{desc, vat};
    VertexLoaderBatch actual{desc, vat};
    if (expected.m_vertex_size != actual.m_vertex_size ||
        std::memcmp(&expected.m_native_vtx_decl, &actual.m_native_vtx_decl,
                    sizeof(PortableVertexDeclaration)) != 0) {
      std::fprintf(stderr, "round %d: the vertices are described differently\n", round);
      return EXIT_FAILURE;
    }

    const int count = round % 7 == 0 ? static_cast<int>(Random(5)) : static_cast<int>(Random(400));
    std::vector<u8> source(count * expected.m_vertex_size + 8);
    for (u8& byte : source)
      byte = round % 3 == 0 ? static_cast<u8>(random_engine() | random_engine() | random_engine()) :
                              static_cast<u8>(random_engine());

    const u32 stride = expected.m_native_vtx_decl.stride;
    std::vector<u8> expected_data(count * stride + 64);
    std::vector<u8> actual_data(count * stride + 64, 0xCD);
    const Caches before;
    const int expected_count = expected.RunVertices(source.data(), expected_data.data(), count);
    const Caches expected_caches;
    before.Restore();
    const int actual_count = actual.RunVertices(source.data(), actual_data.data(), count);
    const Caches actual_caches;

    skipping += expected_count != count;
    if (expected_count != actual_count ||
        std::memcmp(expected_data.data(), actual_data.data(), expected_count * stride) != 0 ||
        !(expected_caches == actual_caches) ||
        expected.m_numLoadedVertices != actual.m_numLoadedVertices) {
      std::fprintf(stderr, "round %d: %d vertices, expected %d of %d, with other data\n", round,
                   actual_count, expected_count, count);
      return EXIT_FAILURE;
    }
    for (int i = 0; i < 64; ++i) {
      if (actual_data[count * stride + i] != 0xCD) {
        std::fprintf(stderr, "round %d: wrote past the last vertex\n", round);
        return EXIT_FAILURE;
      }
    }
  }
  if (skipping < 100) {
    std::fprintf(stderr, "only %d rounds left out vertices\n", skipping);
    return EXIT_FAILURE;
  }

  if (argc > 1 && std::strcmp(argv[1], "--speed") == 0) {
    TVtxDesc desc{};
    VAT vat{};
    desc.low.Position = VertexComponentFormat::Index16;
    desc.low.Normal = VertexComponentFormat::Index16;
    desc.low.Color[0] = VertexComponentFormat::Index16;
    desc.high.TexCoord[0] = VertexComponentFormat::Index16;
    vat.g0.PosElements = CoordComponentCount::XYZ;
    vat.g0.PosFormat = ComponentFormat::Float;
    vat.g0.NormalFormat = ComponentFormat::Short;
    vat.g0.Color0Comp = ColorFormat::RGBA8888;
    vat.g0.Tex0CoordElements = TexComponentCount::ST;
    vat.g0.Tex0CoordFormat = ComponentFormat::Short;
    for (u32 i = 0; i < 12; ++i)
      g_main_cp_state.array_strides[static_cast<CPArray>(i)] = 12;
    VertexLoader slow{desc, vat};
    VertexLoaderBatch fast{desc, vat};
    for (const int count : {4, 12, 40, 400}) {
      std::vector<u8> source(count * slow.m_vertex_size);
      for (size_t i = 0; i < source.size(); i += 2) {
        source[i] = static_cast<u8>(Random(8));
        source[i + 1] = static_cast<u8>(Random(256));
      }
      std::vector<u8> data(count * slow.m_native_vtx_decl.stride + 64);
      const auto measure = [&](VertexLoaderBase& loader) {
        const int runs = 4'000'000 / count;
        const auto start = std::chrono::steady_clock::now();
        for (int i = 0; i < runs; ++i)
          loader.RunVertices(source.data(), data.data(), count);
        const std::chrono::duration<double, std::nano> time =
            std::chrono::steady_clock::now() - start;
        return time.count() / runs / count;
      };
      std::printf("%d vertices at a time: %.2f ns each, before %.2f ns\n", count, measure(fast),
                  measure(slow));
    }
  }
  return EXIT_SUCCESS;
}
