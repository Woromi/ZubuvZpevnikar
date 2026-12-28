#include "zub/core/instrumentbook.hpp"

#include "zub/core/latex.hpp"
#include "zub/core/songheader.hpp"

#include <algorithm>

namespace zub::instrumentbook {

std::expected<std::string, std::string> songCopy(std::string_view songText,
                                                 std::string_view scoreName, bool guitar) {
    std::string song(songText);
    for (const std::string_view key : {"str", "chr"})
        song = songheader::setOption(song, key, std::nullopt);
    if (!guitar)
        for (const std::string_view key : {"cap", "tun"})
            song = songheader::setOption(song, key, std::nullopt);
    song = songheader::setOption(song, "pap", "{a4}");

    const std::string code = latex::stripComments(song);
    const auto begin = code.find("\\beginsong");
    const auto title = begin == std::string::npos ? begin : code.find('{', begin);
    auto end = title == std::string::npos ? std::nullopt : latex::findMatching(code, title);
    if (!end)
        return std::unexpected("no \\beginsong");
    const auto options = code.find_first_not_of(" \t\r\n", *end + 1);
    if (options != std::string::npos && code[options] == '[') {
        int depth = 0;
        for (auto i = options; i < code.size(); ++i) {
            if (code[i] == '\\')
                ++i;
            else if (code[i] == '{')
                ++depth;
            else if (code[i] == '}')
                --depth;
            else if (code[i] == ']' && depth == 0) {
                end = i;
                break;
            }
        }
    }
    // Without the lines that were comments: a blank line would end the header for TeX.
    std::string header;
    const std::string all = code.substr(begin, *end + 1 - begin);
    for (std::size_t from = 0; from < all.size();) {
        const std::size_t to = std::min(all.find('\n', from), all.size() - 1) + 1;
        const std::string line = all.substr(from, to - from);
        if (line.find_first_not_of(" \t\r\n") != std::string::npos)
            header += line;
        from = to;
    }
    return header + "\n\n\\lilypondfile{" + std::string(scoreName) + "}\n\n\\endsong\n";
}

std::expected<std::string, std::string> book(const bookfile::Settings& of,
                                             const std::vector<songbook::Section>& sections,
                                             std::string_view instrument) {
    bookfile::Settings settings;
    settings.bookClass = "velkyzpevnik";
    settings.shading = false;
    settings.title =
        of.title.empty() ? std::string(instrument) : of.title + " – " + std::string(instrument);
    settings.author = of.author;
    if (of.bookClass == settings.bookClass)
        settings.cover = of.cover;
    auto made = bookfile::newBook(settings, "book", {});
    if (!made)
        return std::unexpected(made.error());
    std::string songs;
    for (const songbook::Section& section : sections) {
        if (section.songs.empty())
            continue;
        if (!section.name.empty())
            songs += "\\songsection{" + section.name + "}\n";
        songs += "\\begin{songs}{obsah,obsahAutor}\n";
        for (const std::string& name : section.songs)
            songs += "    \\input{" + name + "}\n";
        songs += "\\end{songs}\n\n";
    }
    const std::string_view empty = "\\begin{songs}{obsah,obsahAutor}\n\n\\end{songs}\n\n";
    const auto at = made->tex.find(empty);
    if (at == std::string::npos)
        return std::unexpected("the new book has no song list");
    return made->tex.replace(at, empty.size(), songs);
}

} // namespace zub::instrumentbook
