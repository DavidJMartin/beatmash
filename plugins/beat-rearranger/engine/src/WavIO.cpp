#include "beat_rearranger/WavIO.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

namespace beat_rearranger {

namespace {

uint32_t rd32(const uint8_t* p) { return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return uint16_t(p[0] | (p[1] << 8)); }

void wr32(std::vector<uint8_t>& v, uint32_t x)
{
    for (int i = 0; i < 4; ++i)
        v.push_back(uint8_t(x >> (8 * i)));
}
void wr16(std::vector<uint8_t>& v, uint16_t x)
{
    v.push_back(uint8_t(x));
    v.push_back(uint8_t(x >> 8));
}

} // namespace

bool readWav(const std::string& path, Loop& out, std::string& error)
{
    std::ifstream f(path, std::ios::binary);
    if (!f)
    {
        error = "can't open " + path;
        return false;
    }
    std::vector<uint8_t> buf((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (buf.size() < 12 || std::memcmp(buf.data(), "RIFF", 4) != 0 || std::memcmp(buf.data() + 8, "WAVE", 4) != 0)
    {
        error = "not a RIFF/WAVE file: " + path;
        return false;
    }

    uint16_t format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    const uint8_t* data = nullptr;
    size_t dataSize = 0;
    size_t pos = 12;
    while (pos + 8 <= buf.size())
    {
        const uint8_t* ck = buf.data() + pos;
        const uint32_t size = rd32(ck + 4);
        const size_t bodyAvail = std::min<size_t>(size, buf.size() - pos - 8);
        if (std::memcmp(ck, "fmt ", 4) == 0 && bodyAvail >= 16)
        {
            format = rd16(ck + 8);
            channels = rd16(ck + 10);
            rate = rd32(ck + 12);
            bits = rd16(ck + 22);
            if (format == 0xFFFE && bodyAvail >= 40)
                format = rd16(ck + 8 + 24); // sub-format GUID starts with the real format tag
        }
        else if (std::memcmp(ck, "data", 4) == 0)
        {
            data = ck + 8;
            dataSize = bodyAvail;
        }
        pos += 8 + size + (size & 1);
    }
    if (!data || channels == 0 || rate == 0)
    {
        error = "missing fmt or data chunk: " + path;
        return false;
    }
    const bool isFloat = format == 3;
    if (!(format == 1 || isFloat) || !(bits == 8 || bits == 16 || bits == 24 || bits == 32 || (isFloat && bits == 64)))
    {
        error = "unsupported WAV format " + std::to_string(format) + " / " + std::to_string(bits) + " bit: " + path;
        return false;
    }

    const size_t bytesPerSample = bits / 8;
    const size_t frames = dataSize / (bytesPerSample * channels);
    out.sampleRate = rate;
    out.channels.assign(channels, std::vector<float>(frames));
    for (size_t i = 0; i < frames; ++i)
    {
        for (size_t ch = 0; ch < channels; ++ch)
        {
            const uint8_t* p = data + (i * channels + ch) * bytesPerSample;
            float v = 0;
            if (isFloat && bits == 32)
            {
                float x;
                std::memcpy(&x, p, 4);
                v = x;
            }
            else if (isFloat && bits == 64)
            {
                double x;
                std::memcpy(&x, p, 8);
                v = float(x);
            }
            else if (bits == 8)
                v = (float(p[0]) - 128.0f) / 128.0f;
            else if (bits == 16)
                v = float(int16_t(rd16(p))) / 32768.0f;
            else if (bits == 24)
            {
                int32_t x = int32_t(uint32_t(p[0]) << 8 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 24) >> 8;
                v = float(x) / 8388608.0f;
            }
            else
                v = float(double(int32_t(rd32(p))) / 2147483648.0);
            out.channels[ch][i] = v;
        }
    }
    return true;
}

bool writeWav(const std::string& path, const std::vector<std::vector<float>>& channels, double sampleRate,
              int bitsPerSample, std::string& error)
{
    if (channels.empty())
    {
        error = "no channels";
        return false;
    }
    const bool isFloat = bitsPerSample == 32;
    const int bits = isFloat ? 32 : 24;
    const uint16_t nch = uint16_t(channels.size());
    const size_t frames = channels[0].size();
    const uint32_t bps = uint32_t(bits / 8);
    const uint32_t dataSize = uint32_t(frames * nch * bps);

    std::vector<uint8_t> v;
    v.reserve(44 + dataSize);
    v.insert(v.end(), { 'R', 'I', 'F', 'F' });
    wr32(v, 36 + dataSize);
    v.insert(v.end(), { 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ' });
    wr32(v, 16);
    wr16(v, isFloat ? 3 : 1);
    wr16(v, nch);
    wr32(v, uint32_t(std::lround(sampleRate)));
    wr32(v, uint32_t(std::lround(sampleRate)) * nch * bps);
    wr16(v, uint16_t(nch * bps));
    wr16(v, uint16_t(bits));
    v.insert(v.end(), { 'd', 'a', 't', 'a' });
    wr32(v, dataSize);
    for (size_t i = 0; i < frames; ++i)
    {
        for (uint16_t ch = 0; ch < nch; ++ch)
        {
            const float x = channels[ch][i];
            if (isFloat)
            {
                uint8_t b[4];
                std::memcpy(b, &x, 4);
                v.insert(v.end(), b, b + 4);
            }
            else
            {
                const double c = std::clamp(double(x), -1.0, 1.0);
                const int32_t s = int32_t(std::lround(c * 8388607.0));
                v.push_back(uint8_t(s));
                v.push_back(uint8_t(s >> 8));
                v.push_back(uint8_t(s >> 16));
            }
        }
    }
    std::ofstream f(path, std::ios::binary);
    if (!f)
    {
        error = "can't write " + path;
        return false;
    }
    f.write(reinterpret_cast<const char*>(v.data()), std::streamsize(v.size()));
    return bool(f);
}

} // namespace beat_rearranger
