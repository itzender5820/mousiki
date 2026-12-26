// Modified by Salman Basheer M S, 2026: native Windows support.
#include "native_duration.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#ifdef _WIN32
#include "common/win/win_compat.h"
#else
#include <unistd.h>
#endif
#include <vector>

#ifdef _WIN32
#define MOUSIKI_O_BINARY O_BINARY
#ifndef O_CLOEXEC
#define O_CLOEXEC O_NOINHERIT
#endif
#else
#define MOUSIKI_O_BINARY 0
#endif

namespace muisc {

namespace {

uint32_t read_be32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
uint64_t read_be64(const uint8_t* p) {
    return (uint64_t(read_be32(p)) << 32) | uint64_t(read_be32(p + 4));
}
uint32_t read_le32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
uint64_t read_le64(const uint8_t* p) {
    return uint64_t(read_le32(p)) | (uint64_t(read_le32(p + 4)) << 32);
}

ssize_t pread_all(int fd, void* buf, size_t len, off_t offset) {
    auto* dst = static_cast<uint8_t*>(buf);
    size_t total = 0;
    while (total < len) {
        #ifdef _WIN32
        ssize_t n = mousiki_pread(fd, dst + total, len - total, offset + static_cast<off_t>(total));
#else
        ssize_t n = pread(fd, dst + total, len - total, offset + static_cast<off_t>(total));
#endif
        if (n < 0) {
            if (errno == EINTR) continue;
            return (total > 0) ? static_cast<ssize_t>(total) : -1;
        }
        if (n == 0) break;
        total += static_cast<size_t>(n);
    }
    return static_cast<ssize_t>(total);
}

// MP4/M4A/AAC 'mvhd' atom.
uint32_t parse_mp4_duration(int fd, off_t file_size) {
    off_t offset = 0;
    uint8_t hdr[8];
    while (offset >= 0 && offset + 8 <= file_size) {
        if (pread_all(fd, hdr, 8, offset) != 8) break;
        uint64_t atom_size = read_be32(hdr);
        off_t hdr_size = 8;
        if (atom_size == 1) {
            uint8_t ext[8];
            if (offset + 16 > file_size || pread_all(fd, ext, 8, offset + 8) != 8) break;
            atom_size = read_be64(ext);
            hdr_size = 16;
        } else if (atom_size == 0) {
            atom_size = static_cast<uint64_t>(file_size - offset);
        }
        if (atom_size < static_cast<uint64_t>(hdr_size)) break;
        if (atom_size > static_cast<uint64_t>(file_size - offset)) break;

        if (std::memcmp(hdr + 4, "moov", 4) == 0) {
            off_t sub_offset = offset + hdr_size;
            off_t moov_end = offset + static_cast<off_t>(atom_size);
            while (sub_offset + 8 <= moov_end) {
                uint8_t sub_hdr[8];
                if (pread_all(fd, sub_hdr, 8, sub_offset) != 8) break;
                uint64_t sub_size = read_be32(sub_hdr);
                off_t sub_hdr_size = 8;
                if (sub_size == 1) {
                    uint8_t ext[8];
                    if (sub_offset + 16 > moov_end || pread_all(fd, ext, 8, sub_offset + 8) != 8) break;
                    sub_size = read_be64(ext);
                    sub_hdr_size = 16;
                } else if (sub_size == 0) {
                    sub_size = static_cast<uint64_t>(moov_end - sub_offset);
                }
                if (sub_size < static_cast<uint64_t>(sub_hdr_size)) break;
                if (sub_size > static_cast<uint64_t>(moov_end - sub_offset)) break;

                if (std::memcmp(sub_hdr + 4, "mvhd", 4) == 0) {
                    uint8_t mvhd[32]{};
                    ssize_t got = pread_all(fd, mvhd, sizeof(mvhd), sub_offset + sub_hdr_size);
                    if (got >= 20 && mvhd[0] == 0) {
                        uint32_t timescale = read_be32(mvhd + 12);
                        uint32_t duration = read_be32(mvhd + 16);
                        if (timescale > 0) return duration / timescale;
                    } else if (got >= 32 && mvhd[0] == 1) {
                        uint32_t timescale = read_be32(mvhd + 20);
                        uint64_t duration = read_be64(mvhd + 24);
                        if (timescale > 0) return static_cast<uint32_t>(duration / timescale);
                    }
                    return 0;
                }
                sub_offset += static_cast<off_t>(sub_size);
            }
        }
        offset += static_cast<off_t>(atom_size);
    }
    return 0;
}

// OGG/Opus/Vorbis: last page's granule position.
uint32_t parse_ogg_duration(int fd, off_t file_size) {
    if (file_size < 64) return 0;

    // Opus granules always use a 48 kHz clock; Vorbis carries its sample rate
    // at byte offset +12 from the "\x01vorbis" identification header.
    uint32_t sample_rate = 48000;
    uint8_t head[256];
    ssize_t hlen = pread_all(fd, head, std::min<size_t>(sizeof(head), static_cast<size_t>(file_size)), 0);
    if (hlen >= 24) {
        static const uint8_t kVorbisMagic[7] = {0x01, 'v', 'o', 'r', 'b', 'i', 's'};
        for (ssize_t i = 0; i + 16 <= hlen; ++i) {
            if (std::memcmp(head + i, "OpusHead", 8) == 0) {
                sample_rate = 48000;
                break;
            }
            if (std::memcmp(head + i, kVorbisMagic, sizeof(kVorbisMagic)) == 0) {
                uint32_t sr = read_le32(head + i + 12);
                if (sr > 0) sample_rate = sr;
                break;
            }
        }
    }

    off_t seek_pos = (file_size > 65536) ? (file_size - 65536) : 0;
    size_t read_len = static_cast<size_t>(file_size - seek_pos);

    std::vector<uint8_t> buf(read_len);
    if (pread_all(fd, buf.data(), read_len, seek_pos) != static_cast<ssize_t>(read_len)) return 0;

    for (ssize_t i = static_cast<ssize_t>(read_len) - 14; i >= 0; --i) {
        if (std::memcmp(buf.data() + i, "OggS", 4) == 0) {
            uint64_t granule = read_le64(buf.data() + i + 6);
            if (granule > 0 && granule != static_cast<uint64_t>(-1)) {
                return static_cast<uint32_t>(granule / sample_rate);
            }
        }
    }
    return 0;
}

// MP3: first valid frame header, Xing/Info VBR field if present, else
// bitrate-based estimate from remaining file size.
uint32_t parse_mp3_duration(int fd, off_t file_size) {
    static const int bitrate_tbl[2][3][16] = {
        {{0, 32, 64, 96, 128, 160, 192, 224, 256, 288, 320, 352, 384, 416, 448, 0},
         {0, 32, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 384, 0},
         {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0}},
        {{0, 32, 48, 56, 64, 80, 96, 112, 128, 144, 160, 176, 192, 224, 256, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0},
         {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0}}};
    static const int freq_tbl[3][4] = {
        {44100, 48000, 32000, 0}, {22050, 24000, 16000, 0}, {11025, 12000, 8000, 0}};

    off_t offset = 0;
    uint8_t id3_hdr[10];
    if (pread_all(fd, id3_hdr, 10, 0) == 10 && std::memcmp(id3_hdr, "ID3", 3) == 0) {
        uint32_t tag_size = ((id3_hdr[6] & 0x7F) << 21) | ((id3_hdr[7] & 0x7F) << 14) |
                             ((id3_hdr[8] & 0x7F) << 7) | (id3_hdr[9] & 0x7F);
        offset = 10 + tag_size;
    }

    uint8_t scan_buf[8192];
    ssize_t read_bytes = pread_all(fd, scan_buf, sizeof(scan_buf), offset);
    if (read_bytes < 4) return 0;

    for (ssize_t i = 0; i < read_bytes - 4; ++i) {
        if (scan_buf[i] == 0xFF && (scan_buf[i + 1] & 0xE0) == 0xE0) {
            uint8_t b1 = scan_buf[i + 1], b2 = scan_buf[i + 2], b3 = scan_buf[i + 3];
            int ver_idx = (b1 >> 3) & 0x03;
            int lay_idx = (b1 >> 1) & 0x03;
            int br_idx = (b2 >> 4) & 0x0F;
            int sr_idx = (b2 >> 2) & 0x03;
            int channel_mode = (b3 >> 6) & 0x03;
            if (ver_idx == 1 || lay_idx == 0 || br_idx == 0x0F || sr_idx == 3) continue;

            int v_slot = (ver_idx == 3) ? 0 : 1;
            int l_slot = (lay_idx == 3) ? 0 : (lay_idx == 2 ? 1 : 2);
            int freq_ver = (ver_idx == 3) ? 0 : (ver_idx == 2 ? 1 : 2);
            int bitrate_kbps = bitrate_tbl[v_slot][l_slot][br_idx];
            int sample_rate = freq_tbl[freq_ver][sr_idx];
            if (bitrate_kbps == 0 || sample_rate == 0) continue;

            int xing_offset = (ver_idx == 3) ? (channel_mode == 3 ? 17 : 32) : (channel_mode == 3 ? 9 : 17);
            if (i + 4 + xing_offset + 12 < read_bytes) {
                const uint8_t* xing_ptr = scan_buf + i + 4 + xing_offset;
                if (std::memcmp(xing_ptr, "Xing", 4) == 0 || std::memcmp(xing_ptr, "Info", 4) == 0) {
                    uint32_t flags = read_be32(xing_ptr + 4);
                    if (flags & 0x01) {
                        uint32_t total_frames = read_be32(xing_ptr + 8);
                        int samples_per_frame = (lay_idx == 3) ? 384 : ((ver_idx == 3) ? 1152 : 576);
                        return static_cast<uint32_t>((uint64_t(total_frames) * samples_per_frame) / sample_rate);
                    }
                }
            }
            off_t audio_bytes = (file_size > offset) ? (file_size - offset) : 0;
            return static_cast<uint32_t>((static_cast<uint64_t>(audio_bytes) * 8ULL) /
                                         (static_cast<uint64_t>(bitrate_kbps) * 1000ULL));
        }
    }
    return 0;
}

// FLAC STREAMINFO block.
uint32_t parse_flac_duration(int fd) {
    uint8_t buf[42];
    if (pread_all(fd, buf, 42, 0) != 42 || std::memcmp(buf, "fLaC", 4) != 0 || (buf[4] & 0x7F) != 0) return 0;
    uint32_t sample_rate = (uint32_t(buf[18]) << 12) | (uint32_t(buf[19]) << 4) | (uint32_t(buf[20]) >> 4);
    uint64_t total_samples = (uint64_t(buf[20] & 0x0F) << 32) | (uint64_t(buf[21]) << 24) |
                              (uint64_t(buf[22]) << 16) | (uint64_t(buf[23]) << 8) | uint64_t(buf[24]);
    return (sample_rate > 0) ? static_cast<uint32_t>(total_samples / sample_rate) : 0;
}

} // namespace

uint32_t probe_duration_native(const fs::path& path) {
    int fd = open(path.string().c_str(), O_RDONLY | MOUSIKI_O_BINARY);
    if (fd < 0) return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        return 0;
    }

    uint32_t duration = 0;
    std::string ext = path.extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (ext == ".m4a" || ext == ".mp4" || ext == ".aac") duration = parse_mp4_duration(fd, st.st_size);
    else if (ext == ".opus" || ext == ".ogg") duration = parse_ogg_duration(fd, st.st_size);
    else if (ext == ".mp3") duration = parse_mp3_duration(fd, st.st_size);
    else if (ext == ".flac") duration = parse_flac_duration(fd);

    close(fd);
    return duration;
}

} // namespace muisc
