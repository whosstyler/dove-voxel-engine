#include "game/SaveFile.h"

#include <windows.h>

#include <cstdio>
#include <cstring>

namespace
{
constexpr char MAGIC[4] = {'V', 'X', 'S', 'V'};
}

void SaveWriter::Raw(const void* data, size_t size)
{
    const uint8_t* p = static_cast<const uint8_t*>(data);
    m_data.insert(m_data.end(), p, p + size);
}

void SaveWriter::Str(const std::string& s)
{
    U32(static_cast<uint32_t>(s.size()));
    Raw(s.data(), s.size());
}

void SaveWriter::BeginSection(const std::string& name)
{
    if (m_open) EndSection();
    if (m_data.empty())
    {
        Raw(MAGIC, 4);
        U32(SAVE_VERSION);
    }
    Str(name);
    m_sectionStart = m_data.size();
    U32(0);
    m_open = true;
}

void SaveWriter::EndSection()
{
    if (!m_open) return;
    uint32_t len = static_cast<uint32_t>(m_data.size() - m_sectionStart - 4);
    std::memcpy(&m_data[m_sectionStart], &len, 4);
    m_open = false;
}

bool SaveWriter::WriteFile(const std::string& path) const
{
    if (m_open) const_cast<SaveWriter*>(this)->EndSection();
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) CreateDirectoryA(path.substr(0, slash).c_str(), nullptr);
    std::string tmp = path + ".tmp";
    FILE* f = nullptr;
    if (fopen_s(&f, tmp.c_str(), "wb") != 0 || !f) return false;
    bool ok = fwrite(m_data.data(), 1, m_data.size(), f) == m_data.size();
    fclose(f);
    if (!ok) return false;
    return MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}

bool SaveReader::ReadFile(const std::string& path)
{
    FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0 || !f) return false;
    std::vector<uint8_t> bytes;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0)
    {
        bytes.resize(static_cast<size_t>(size));
        if (fread(bytes.data(), 1, bytes.size(), f) != bytes.size()) bytes.clear();
    }
    fclose(f);
    return LoadBytes(std::move(bytes));
}

bool SaveReader::LoadBytes(std::vector<uint8_t> bytes)
{
    m_data = std::move(bytes);
    m_sections.clear();
    m_ok = true;
    if (m_data.size() < 8 || std::memcmp(m_data.data(), MAGIC, 4) != 0) return false;
    m_pos = 8;
    m_end = m_data.size();
    while (m_pos + 8 <= m_data.size())
    {
        Section s;
        s.name = Str();
        uint32_t len = U32();
        if (!m_ok || m_pos + len > m_data.size()) break;
        s.offset = m_pos;
        s.size = len;
        m_sections.push_back(s);
        m_pos += len;
    }
    m_pos = m_end = 0;
    m_ok = true;
    return true;
}

bool SaveReader::OpenSection(const std::string& name)
{
    for (const auto& s : m_sections)
        if (s.name == name)
        {
            m_pos = s.offset;
            m_end = s.offset + s.size;
            m_ok = true;
            return true;
        }
    return false;
}

bool SaveReader::HasSection(const std::string& name) const
{
    for (const auto& s : m_sections)
        if (s.name == name) return true;
    return false;
}

std::vector<std::string> SaveReader::SectionNames() const
{
    std::vector<std::string> n;
    for (const auto& s : m_sections) n.push_back(s.name);
    return n;
}

void SaveReader::Raw(void* out, size_t size)
{
    if (m_pos + size > m_end)
    {
        std::memset(out, 0, size);
        m_ok = false;
        m_pos = m_end;
        return;
    }
    std::memcpy(out, &m_data[m_pos], size);
    m_pos += size;
}

std::string SaveReader::Str()
{
    uint32_t n = U32();
    if (!m_ok || m_pos + n > m_end)
    {
        m_ok = false;
        return {};
    }
    std::string s(reinterpret_cast<const char*>(&m_data[m_pos]), n);
    m_pos += n;
    return s;
}

std::string SaveDirectory()
{
    char buf[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
    std::string p(buf, n);
    size_t slash = p.find_last_of("/\\");
    p = slash == std::string::npos ? std::string() : p.substr(0, slash + 1);
    return p + "saves\\";
}
