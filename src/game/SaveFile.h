#pragma once
#include <cstdint>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------------------------
// Binary save file made of named sections: [magic "VXSV"][version u32] then repeated
// [name: str][length: u32][payload]. Each system writes its own section; unknown sections are skipped on
// load and missing ones leave the system at its defaults, so saves survive adding/removing systems.
// Saves live in "saves/<slot>.sav" next to the executable.
// ---------------------------------------------------------------------------------------------
class SaveWriter
{
public:
    void BeginSection(const std::string& name);
    void EndSection();

    void U8(uint8_t v) { Raw(&v, 1); }
    void U16(uint16_t v) { Raw(&v, 2); }
    void U32(uint32_t v) { Raw(&v, 4); }
    void I32(int32_t v) { Raw(&v, 4); }
    void I64(int64_t v) { Raw(&v, 8); }
    void F32(float v) { Raw(&v, 4); }
    void Bool(bool v) { U8(v ? 1 : 0); }
    void Str(const std::string& s);
    void Raw(const void* data, size_t size);

    bool WriteFile(const std::string& path) const; // creates the folder if needed
    const std::vector<uint8_t>& Bytes() const { return m_data; }

private:
    std::vector<uint8_t> m_data;
    size_t m_sectionStart = 0; // offset of the length field of the open section
    bool m_open = false;
};

class SaveReader
{
public:
    bool ReadFile(const std::string& path);
    bool LoadBytes(std::vector<uint8_t> bytes);
    // Positions the reader at the start of the named section's payload; false if absent.
    // Reads past the end of a section return zeros and set !Ok().
    bool OpenSection(const std::string& name);
    bool HasSection(const std::string& name) const;
    std::vector<std::string> SectionNames() const;

    uint8_t U8() { uint8_t v = 0; Raw(&v, 1); return v; }
    uint16_t U16() { uint16_t v = 0; Raw(&v, 2); return v; }
    uint32_t U32() { uint32_t v = 0; Raw(&v, 4); return v; }
    int32_t I32() { int32_t v = 0; Raw(&v, 4); return v; }
    int64_t I64() { int64_t v = 0; Raw(&v, 8); return v; }
    float F32() { float v = 0; Raw(&v, 4); return v; }
    bool Bool() { return U8() != 0; }
    std::string Str();
    void Raw(void* out, size_t size);
    bool Ok() const { return m_ok; }
    // Bytes left in the open section.
    size_t Remaining() const { return m_end > m_pos ? m_end - m_pos : 0; }

private:
    struct Section
    {
        std::string name;
        size_t offset = 0, size = 0;
    };
    std::vector<uint8_t> m_data;
    std::vector<Section> m_sections;
    size_t m_pos = 0, m_end = 0;
    bool m_ok = true;
};

// Folder holding saves ("<exe dir>/saves"), with a trailing slash.
std::string SaveDirectory();
constexpr uint32_t SAVE_VERSION = 1;
