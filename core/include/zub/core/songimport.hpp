#pragma once

#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Importing a song with the chords_converter CLI (../chords_converter). core prepares the run
// and interprets its result; the app runs the process (QProcess) in a fresh work dir.
//
// The converter writes out/latex/<Artist>/<Title>.tex relative to its working directory and
// prints "Saving output to: <path>" on success. It exits 1 when the song could not be read or
// written, 2 for a wrong command line. Older versions exited 0 after a failed write, so success
// also requires the file to exist.
namespace zub::songimport {

struct Request {
    std::filesystem::path converter; // the chords_converter executable
    std::filesystem::path workDir;   // a fresh, empty directory for this run
    std::string source;              // an http(s) URL, or a saved .html / .txt file
};

struct Command {
    std::string program;
    std::vector<std::string> arguments; // {source, "latex"}; a file source is made absolute
    std::filesystem::path workingDirectory;
};

// Validates the request (source is an http:// or https:// URL, or an existing regular file;
// workDir is absolute; converter is non-empty), creates workDir, and returns the command.
std::expected<Command, std::string> prepare(const Request& request);

enum class FailureKind {
    BotCheck,        // the site answered with a bot check (Cloudflare, Ultimate Guitar)
    UnsupportedSite, // no parser for the URL
    Network,         // the request failed (DNS, timeout, refused, ...)
    Http,            // the site answered with an HTTP error status
    InvalidInput,    // not a URL, not an existing file, file not UTF-8, ...
    Other,           // anything else, including "exited 0 but no output file"
};

struct Failure {
    FailureKind kind = FailureKind::Other;
    std::string message; // the converter's own message (multi-line), or ours
};

struct Imported {
    std::string inputName;             // "Artist/Title", from the output path
    std::string content;               // the .tex the converter wrote
    std::vector<std::string> warnings; // "Warning: ..." lines from stderr
};

// Interprets a finished run: the exit code and what the converter printed. On success reads
// the output file from workDir.
std::expected<Imported, Failure> interpret(int exitCode, std::string_view standardOutput,
                                           std::string_view standardError,
                                           const std::filesystem::path& workDir);

struct Destination {
    std::filesystem::path path;
    std::string inputName;
};

// Where an imported (or new) song belongs: <songbookRoot>/songs/<collection>/<inputName>.tex.
// Reuses an existing artist folder of that collection whose name matches case-insensitively
// (ASCII), so "AcDc/X" goes into an existing "ACDC/" folder as "ACDC/X"; the title keeps the
// converter's spelling.
Destination destination(const std::filesystem::path& songbookRoot, std::string_view inputName,
                        std::string_view collection = "chords");

// A folder a song credited to several artists may go in. The songbook keeps such a song in one
// artist's folder, the main artist's ("NickCave/" for by={Nick Cave, Kylie Minogue}, not always the
// first: "AgFlek/" for by={Vlasta Redl, AG\ Flek}), or in the folder a duo has of its own, the
// surnames together ("SuchySlitr/" for by={Jiří Suchý, Jiří Šlitr}); never in one named after the
// whole credit, which is the folder chords_converter writes.
struct ArtistFolder {
    std::string folder; // as it is spelled on disk when it exists, else fileNameOf
    std::string who;    // the artist, or the credit ("Jiří Suchý, Jiří Šlitr") for the duo's
    bool exists = false;
};

// The artists a by={...} value credits: split at its commas outside braces (the converter and
// the songbook list artists with commas alone), each turned to display text ("AG\ Flek" ->
// "AG Flek") and trimmed. Empty parts are left out.
std::vector<std::string> creditedArtists(std::string_view by);

// The folders of <collection> a song credited as by={...} may go in, the likeliest first: a
// duo's folder that exists, then the artists' folders that exist, then the others in the order
// of the credit (the first artist's first), the duo's last. Empty when the credit names fewer
// than two artists: there is nothing to choose.
std::vector<ArtistFolder> artistFolders(const std::filesystem::path& songbookRoot,
                                        std::string_view by,
                                        std::string_view collection = "chords");

// An existing song file with the same Artist/Title in any collection (zub::collections: a book's
// \input finds one name only), compared case-insensitively (ASCII), e.g. "AcDc/HighwayToHell"
// finds songs/chords/ACDC/HighwayToHell.tex.
std::optional<std::filesystem::path> existingSong(const std::filesystem::path& songbookRoot,
                                                  std::string_view inputName);

// The file name chords_converter gives an artist or a title (its sanitize_filename: heck's
// to_upper_camel_case, then deunicode): words (split at anything but letters and digits, and
// where a lowercase letter meets an uppercase one or an uppercase run ends) joined, each with
// its first letter uppercase and the rest lowercase; diacritics dropped ("Žluťoučký kůň" ->
// "ZlutouckyKun", "AC/DC" -> "AcDc", "21 Guns" -> "21Guns"). Two rules follow the songbook's
// hand-named files instead of the converter: an apostrophe does not split a word ("It's my
// life" -> "ItsMyLife") and "&" is "And". Letters it cannot spell in ASCII (outside Latin-1 and
// Latin Extended-A) are left out. Empty when nothing is left.
std::string fileNameOf(std::string_view name);

// A new song by hand: the header of the converter's drafts (by, the keys to fill in commented
// out, lang among them, tun={Standard}, pap={}), then one empty verse with the cursor in it, and
// \endsong. Title and artist are escaped for LaTeX.
struct NewSong {
    std::string text;
    std::size_t cursor; // byte offset: inside the verse
};
NewSong newSong(std::string_view title, std::string_view artist);

} // namespace zub::songimport
