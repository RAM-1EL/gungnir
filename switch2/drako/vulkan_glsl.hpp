#pragma once
// Switch 2 (drako3d): the GLSL plume's deko3d back end hands to uam (OpenGL dialect) made acceptable to glslang's
// Vulkan rules, whose SPIR-V uam2rt compiles (uam2rt_api.cpp).
//   - gl_VertexID / gl_InstanceID are gl_VertexIndex / gl_InstanceIndex in Vulkan GLSL
//     (with no base vertex or instance, as deko3d draws, they are the same numbers);
//   - a write of gl_PointSize is dropped: in SPIR-V it is the PointSize built-in, which NAK (uam2rt's compiler)
//     refuses ("Invalid varying slot"), and nothing draws points;
//   - ff13 port: GL_ARB_bindless_texture (fnxf_xiii's shaders build every texture from a deko3d handle,
//     sampler2D(uvec2(image id | sampler id << 20, 0))), which SPIR-V has not: each such constructor becomes an element
//     of an unsized sampler array in descriptor set 7, dk_raw_sampler2D[handle], which our uam2 patch
//     (uam2-raw-handles.patch) compiles to the same bindless texture instruction with that handle.
#include <string>
#include <iterator>
#include <string_view>

namespace swdk_s2 {
namespace detail {
inline bool ident_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

// Removes every line that starts (after blanks) with the given directive text; returns whether one was removed.
inline bool erase_directive(std::string& s, std::string_view directive) {
    bool any = false;
    size_t line = 0;
    while (line < s.size()) {
        size_t nl = s.find('\n', line);
        if (nl == std::string::npos) nl = s.size();
        size_t p = line;
        while (p < nl && (s[p] == ' ' || s[p] == '\t')) ++p;
        if (s.compare(p, directive.size(), directive) == 0) {
            s.erase(line, nl + (nl < s.size() ? 1 : 0) - line);
            any = true;
            continue;
        }
        line = nl + 1;
    }
    return any;
}

// The bindless constructors, longest names first (usampler2D before sampler2D is handled by the word check).
inline constexpr std::string_view kSamplerTypes[] = {
    "sampler2DArray", "samplerCubeArray", "sampler2DMS", "sampler1D", "sampler2D", "sampler3D", "samplerCube",
    "isampler2DArray", "isampler2D", "isampler3D", "isamplerCube",
    "usampler2DArray", "usampler2D", "usampler3D", "usamplerCube",
};

// Local sampler variables (Vulkan GLSL has none): "T name = T(handle);" becomes "uint dk_h_name = (handle).x;" and
// name a macro for dk_raw_T[dk_h_name] until the end of its block. Returns the types used (kSamplerTypes bits).
inline unsigned local_samplers(std::string& s) {
    unsigned used = 0;
    size_t line = 0;
    while (line < s.size()) {
        size_t p = line;
        while (p < s.size() && (s[p] == ' ' || s[p] == '\t')) ++p;
        size_t next = s.find('\n', line);
        next = next == std::string::npos ? s.size() : next + 1;
        for (size_t t = 0; t < std::size(kSamplerTypes); ++t) {
            const std::string_view type = kSamplerTypes[t];
            if (s.compare(p, type.size(), type) != 0 || p + type.size() >= s.size() || s[p + type.size()] != ' ')
                continue;
            size_t n = p + type.size();
            while (n < s.size() && s[n] == ' ') ++n;
            size_t ne = n;
            while (ne < s.size() && ident_char(s[ne])) ++ne;
            if (ne == n) break;
            const std::string name = s.substr(n, ne - n);
            size_t q = ne;
            while (q < s.size() && s[q] == ' ') ++q;
            if (q >= s.size() || s[q] != '=') break;
            ++q;
            while (q < s.size() && s[q] == ' ') ++q;
            if (s.compare(q, type.size(), type) != 0 || q + type.size() >= s.size() || s[q + type.size()] != '(') break;
            const size_t open = q + type.size();
            int depth = 0;
            size_t close = std::string::npos;
            bool comma = false;
            for (size_t k = open; k < s.size(); ++k) {
                if (s[k] == '(' || s[k] == '[') ++depth;
                else if (s[k] == ')' || s[k] == ']') {
                    if (--depth == 0) {
                        close = k;
                        break;
                    }
                } else if (s[k] == ',' && depth == 1) comma = true;
            }
            if (close == std::string::npos || comma || close + 1 >= s.size() || s[close + 1] != ';') break;
            // The end of the enclosing block: the first '}' that closes it.
            int braces = 0;
            size_t block_end = std::string::npos;
            for (size_t k = close; k < s.size(); ++k) {
                if (s[k] == '{') ++braces;
                else if (s[k] == '}' && braces-- == 0) {
                    block_end = k;
                    break;
                }
            }
            if (block_end == std::string::npos) break;
            const std::string tname(type);
            s.insert(block_end, "\n#undef " + name + "\n");
            const std::string repl = "uint dk_h_" + name + " = (" + s.substr(open + 1, close - open - 1) + ").x;\n#define " +
                                     name + " dk_raw_" + tname + "[dk_h_" + name + "]\n";
            s.replace(p, close + 2 - p, repl);
            next = p + repl.size();
            used |= 1u << t;
            break;
        }
        line = next;
    }
    return used;
}
}  // namespace detail

inline std::string vulkan_glsl(const char* glsl) {
    std::string s(glsl);
    for (size_t at = s.find("gl_PointSize"); at != std::string::npos; at = s.find("gl_PointSize", at)) {
        const size_t semi = s.find(';', at);
        const size_t eq = s.find('=', at);
        if (semi == std::string::npos || eq == std::string::npos || eq > semi) {
            at += 12;
            continue;
        }
        s.erase(at, semi + 1 - at);
    }

    // Bindless constructors T(handle) -> dk_raw_T[(handle).x] (one argument: a handle; T(texture, sampler) stays).
    unsigned used = 0;
    if (detail::erase_directive(s, "#extension GL_ARB_bindless_texture")) {
        used |= detail::local_samplers(s);
        std::string out;
        out.reserve(s.size() + s.size() / 8);
        size_t i = 0;
        while (i < s.size()) {
            bool replaced = false;
            if (detail::ident_char(s[i]) && (i == 0 || !detail::ident_char(s[i - 1]))) {
                for (size_t t = 0; t < std::size(detail::kSamplerTypes); ++t) {
                    const std::string_view type = detail::kSamplerTypes[t];
                    const size_t open = i + type.size();
                    if (s.compare(i, type.size(), type) != 0 || open >= s.size() || s[open] != '(') continue;
                    // The matching ')' and whether a comma sits at the top level.
                    int depth = 0;
                    bool comma = false;
                    size_t close = std::string::npos;
                    for (size_t k = open; k < s.size(); ++k) {
                        const char c = s[k];
                        if (c == '(' || c == '[') ++depth;
                        else if (c == ')' || c == ']') {
                            if (--depth == 0) {
                                close = k;
                                break;
                            }
                        } else if (c == ',' && depth == 1) comma = true;
                    }
                    if (close == std::string::npos || comma) break;
                    out += "dk_raw_";
                    out += type;
                    out += "[(";
                    out.append(s, open + 1, close - open - 1);
                    out += ").x]";
                    used |= 1u << t;
                    i = close + 1;
                    replaced = true;
                    break;
                }
            }
            if (!replaced) {
                // Copy the whole identifier (a type name inside a longer word is not a constructor).
                if (detail::ident_char(s[i])) {
                    size_t e = i;
                    while (e < s.size() && detail::ident_char(s[e])) ++e;
                    out.append(s, i, e - i);
                    i = e;
                } else {
                    out += s[i++];
                }
            }
        }
        s.swap(out);
    }

    std::string head =
        "#define gl_VertexID gl_VertexIndex\n"
        "#define gl_InstanceID gl_InstanceIndex\n";
    if (used) head.insert(0, "#extension GL_EXT_nonuniform_qualifier : require\n");
    size_t at = 0;
    if (s.compare(0, 8, "#version") == 0) {
        at = s.find('\n');
        at = at == std::string::npos ? s.size() : at + 1;
        while (s.compare(at, 10, "#extension") == 0) {
            const size_t nl = s.find('\n', at);
            at = nl == std::string::npos ? s.size() : nl + 1;
        }
    }
    s.insert(at, head);

    if (used) {
        // The arrays after the last #extension line (declarations may not come before one).
        std::string decl;
        for (size_t t = 0; t < std::size(detail::kSamplerTypes); ++t)
            if (used & (1u << t))
                decl += "layout(set = 7, binding = " + std::to_string(t) + ") uniform " +
                        std::string(detail::kSamplerTypes[t]) + " dk_raw_" + std::string(detail::kSamplerTypes[t]) +
                        "[];\n";
        size_t after = at + head.size();
        for (size_t p = s.find("#extension", after); p != std::string::npos; p = s.find("#extension", p + 10)) {
            if (p > 0 && s[p - 1] != '\n') continue;
            const size_t nl = s.find('\n', p);
            after = nl == std::string::npos ? s.size() : nl + 1;
        }
        s.insert(after, decl);
    }
    return s;
}
}  // namespace swdk_s2
