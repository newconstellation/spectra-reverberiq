#pragma once

// Small WAV reader / writer for the offline tools (not the plugin).
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <vector>

namespace vrq::test
{

    struct Audio { double rate = 48000.0; int channels = 0; std::vector<float> samples; };

    inline bool readWav (const char* path, Audio& a)
    {
        std::ifstream f (path, std::ios::binary);
        if (! f) return false;
        std::vector<char> d ((std::istreambuf_iterator<char> (f)), {});
        if (d.size() < 12 || std::memcmp (d.data(), "RIFF", 4) != 0 || std::memcmp (d.data() + 8, "WAVE", 4) != 0)
            return false;
        auto u16 = [&] (size_t o) { std::uint16_t v; std::memcpy (&v, d.data() + o, 2); return v; };
        auto u32 = [&] (size_t o) { std::uint32_t v; std::memcpy (&v, d.data() + o, 4); return v; };
        int format = 0, bits = 0;
        for (size_t o = 12; o + 8 <= d.size();)
        {
            const auto size = u32 (o + 4);
            if (std::memcmp (d.data() + o, "fmt ", 4) == 0)
            {
                format = u16 (o + 8);
                a.channels = u16 (o + 10);
                a.rate = u32 (o + 12);
                bits = u16 (o + 22);
                if (format == 0xFFFE && size >= 26) format = u16 (o + 32);   // extensible
            }
            else if (std::memcmp (d.data() + o, "data", 4) == 0 && a.channels > 0)
            {
                const size_t bytes = bits / 8, n = std::min<size_t> (size, d.size() - o - 8) / bytes;
                a.samples.resize (n);
                const char* p = d.data() + o + 8;
                for (size_t i = 0; i < n; ++i, p += bytes)
                {
                    if (format == 3 && bits == 32) { float v; std::memcpy (&v, p, 4); a.samples[i] = v; }
                    else if (format == 1 && bits == 16) { std::int16_t v; std::memcpy (&v, p, 2); a.samples[i] = v / 32768.0f; }
                    else if (format == 1 && bits == 24)
                    {
                        std::int32_t v = (std::uint8_t) p[0] | ((std::uint8_t) p[1] << 8) | ((std::int8_t) p[2] << 16);
                        a.samples[i] = (float) v / 8388608.0f;
                    }
                    else return false;
                }
                return true;
            }
            o += 8 + size + (size & 1);
        }
        return false;
    }

    /** 32-bit float, interleaved (no clipping: dry + room can pass 0 dBFS). */
    inline bool writeWavFloat (const char* path, const std::vector<float>& x, int channels, double rate)
    {
        std::ofstream f (path, std::ios::binary);
        if (! f) return false;
        const std::uint32_t dataBytes = (std::uint32_t) (x.size() * 4);
        auto u32 = [&] (std::uint32_t v) { f.write ((const char*) &v, 4); };
        auto u16 = [&] (std::uint16_t v) { f.write ((const char*) &v, 2); };
        f.write ("RIFF", 4); u32 (36 + dataBytes); f.write ("WAVE", 4);
        f.write ("fmt ", 4); u32 (16); u16 (3); u16 ((std::uint16_t) channels);
        u32 ((std::uint32_t) rate); u32 ((std::uint32_t) rate * (std::uint32_t) channels * 4);
        u16 ((std::uint16_t) (channels * 4)); u16 (32);
        f.write ("data", 4); u32 (dataBytes);
        f.write ((const char*) x.data(), (std::streamsize) dataBytes);
        return (bool) f;
    }

    /** 24-bit PCM, interleaved. */
    inline bool writeWav24 (const char* path, const std::vector<float>& x, int channels, double rate)
    {
        std::ofstream f (path, std::ios::binary);
        if (! f) return false;
        const std::uint32_t dataBytes = (std::uint32_t) (x.size() * 3);
        auto u32 = [&] (std::uint32_t v) { f.write ((const char*) &v, 4); };
        auto u16 = [&] (std::uint16_t v) { f.write ((const char*) &v, 2); };
        f.write ("RIFF", 4); u32 (36 + dataBytes); f.write ("WAVE", 4);
        f.write ("fmt ", 4); u32 (16); u16 (1); u16 ((std::uint16_t) channels);
        u32 ((std::uint32_t) rate); u32 ((std::uint32_t) rate * (std::uint32_t) channels * 3);
        u16 ((std::uint16_t) (channels * 3)); u16 (24);
        f.write ("data", 4); u32 (dataBytes);
        std::vector<char> buf (x.size() * 3);
        for (size_t i = 0; i < x.size(); ++i)
        {
            const auto v = (std::int32_t) std::lround (std::clamp (x[i], -1.0f, 1.0f - 1.0f / 8388608.0f) * 8388608.0f);
            buf[i * 3] = (char) (v & 0xff); buf[i * 3 + 1] = (char) ((v >> 8) & 0xff); buf[i * 3 + 2] = (char) ((v >> 16) & 0xff);
        }
        f.write (buf.data(), (std::streamsize) buf.size());
        return (bool) f;
    }
}
