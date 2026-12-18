#pragma once

#include <Windows.h>
#include <cstdint>
#include <list>
#include <string>
#include <vector>
#include "../../Types.h"
#include "Colorizer.h"

namespace Wenv::Apps
{

struct FileLine
{
	std::string raw_data;

	// The newline that follows the line content in the file ("\\r\\n" or
	// "\\n"); empty for the last line when the file does not end with a
	// newline
	std::string newline;

	// The color ranges the colorizer of the file assigned to the line; empty
	// when the file has no colorizer for its extension
	std::vector<Colorizers::ColorRange> ranges;
};

// The encoding a file was opened with. It is detected from the first bytes of
// the file and remembered in the persistent context, so the file is saved
// back in the same encoding. The content of the editor is always UTF-8. A
// code_page entry keeps a single-byte Windows code page (including the
// ISO-8859 family) selected by the encoding modal.
enum class FileEncoding
{
	utf8,
	utf16,
	binary,
	code_page
};

// The total number of lines is not known until the entire file is loaded.
// Use this as the line count when it is still unknown.
constexpr int UNKNOWN_LINE_COUNT = -1;

// Expand tabs to tab_width-column stops and convert the raw UTF-8 line to display text.
// tab_width must be positive.
// Returns the expanded string and a list of (position, length) pairs for each tab expansion.
// position = column of the first space of the tab expansion, length = expansion width including the arrow.
std::pair<std::wstring, std::vector<std::pair<int, int>>> expand_tabs (const std::string &line, int tab_width);

// The byte length of the utf-8 character sequence starting with the given
// lead byte; a malformed lead byte is treated as a single byte
int utf8_char_length (char lead);

// The byte offset of the start of the utf-8 character immediately to the right
// of the given byte position on the line, or the end of the line if none
int utf8_next_pos (const std::string &raw, int pos);

// The byte offset of the start of the utf-8 character immediately to the left
// of the given byte position on the line, or 0 if none
int utf8_prev_pos (const std::string &raw, int pos);

// Convert a whole byte sequence with Win32. An empty result means the source
// could not be converted (or was empty)
std::wstring decode_multibyte (const std::string &bytes, UINT code_page, DWORD flags = 0);

// On Windows a wchar_t is one UTF-16 code unit, so UTF-16 needs no Win32
// conversion: the code units are copied, swapping the bytes of the big endian
// flavor
std::wstring utf16_to_wide (const std::string &raw, bool be);

// Binary content is exposed as one character per byte, so every byte can be
// displayed, edited and written back unchanged
std::string binary_to_utf8 (const std::string &raw);

// The tab width of the file editor, stored in the given persistent context, so
// it survives restarts. A fresh environment uses 4. The width is kept within
// the 1..9 range the display assumes
int * get_tab_width (::Wenv::Context *persistent_context);

// Set the next tab width of the given persistent context: 4 -> 8 -> 2 -> 4 ...
void cycle_tab_width (::Wenv::Context *persistent_context);

class File;

// The raw length of the given line of the file, before the tab expansion;
// a line beyond the loaded content has length zero
int file_line_length (File *file, int line);

// The display position of the given raw position in the given line: the width
// of the tab-expanded part of the line before the position. A tab under the
// position is displayed at the beginning of its expansion, the positions
// beyond the line end occupy one cell each
int file_line_display_pos (File *file, int line, int pos, int tab_width);

// The inverse of file_line_display_pos: the raw position in the given line of
// the given display position. The largest raw position displayed not past the
// given display position is taken, so a display position within a tab
// expansion is converted to the beginning of the tab; the display positions
// past the line end occupy one cell each
int file_line_raw_pos (File *file, int line, int display_pos, int tab_width);

class File
{
	std::wstring path;
	HANDLE handle = INVALID_HANDLE_VALUE;
	std::uint64_t total_size = 0;
	std::uint64_t bytes_read = 0;
	int bom_offset = 0;
	bool fully_loaded = false;

	// The encoding of the file on disk and the byte order of its UTF-16 content
	FileEncoding encoding = FileEncoding::utf8;
	bool utf16_be = false;

	// The code page of a FileEncoding::code_page file
	int encoding_code_page = 0;

	// The tab width longest_expanded was measured with
	int measured_tab_width = 4;

	// While the raw (hex) editing is on, the exact bytes kept in raw_data
	// are the authoritative content of the file and the lines above are
	// only a stale representation of it
	bool raw_editing = false;
	std::string raw_data;

	// The colorizer selected for the extension of the file; null when the
	// extension has none
	Colorizers::Colorizer * colorizer = nullptr;

	// Give the given line its color ranges; the line is fed to the colorizer
	// in the order the lines are loaded, together with the last range of the
	// previous line so a range spanning the line break can be continued
	void colorize_line (FileLine &line, const Colorizers::ColorRange *previous_range);

	// Feed the lines starting from the given index; the trailing line that is
	// still being read is skipped, so every line reaches the colorizer whole
	void colorize_lines (std::size_t start);

	// Restart the colorizer and colorize the whole loaded content
	void reset_colorization ();

public:
	std::list<FileLine> lines;
	std::size_t longest_expanded = 0;

	// The newline of the file as determined on opening: the most common of
	// the first few newlines of the content, the Windows CRLF by default
	std::string newline = "\r\n";

	// The persistent context keeps the encoding of the file between sessions;
	// without one the encoding is only detected for this opening
	File (const std::wstring &path, ::Wenv::Context *persistent_context = nullptr);
	~File ();

	File (const File &) = delete;
	File &operator= (const File &) = delete;

	bool is_loaded () const { return handle != INVALID_HANDLE_VALUE || fully_loaded; }
	bool is_fully_loaded () const { return fully_loaded; }
	std::uint64_t get_file_size () const { return raw_editing ? raw_data.size () : total_size; }
	FileEncoding get_encoding () const { return encoding; }

	// Start the raw (hex) editing: the current content is serialized into
	// the byte buffer, which becomes the authoritative content until the
	// editing ends
	void begin_raw_editing ();

	// End the raw editing: the text lines are rebuilt from the edited bytes
	void end_raw_editing ();
	bool is_raw_editing () const { return raw_editing; }

	// The byte buffer the raw editing works with
	std::string & raw_buffer () { return raw_data; }
	const std::string & raw_buffer () const { return raw_data; }

	// Encode the given text in the encoding of the file, for the byte-level
	// (hex) editor; characters the encoding cannot represent become '?'
	std::string encode_text (const std::wstring &text) const;

	// The code page that represents the encoding: 65001 for UTF-8, 1200/1201
	// for the little/big endian UTF-16, -1 for binary and the Windows code
	// page for FileEncoding::code_page
	int get_code_page () const;

	int get_line_count () const { return fully_loaded ? (int) lines.size () : UNKNOWN_LINE_COUNT; }

	// Expand the line with the current tab width and widen longest_expanded
	// accordingly; must be called after the line content has changed
	void measure (const FileLine &line);

	// Colorize the given line again after an edit and keep colorizing the
	// following lines while the last range of a line changes: the next line
	// depends only on that range of the previous one. The lines before
	// stable_from were inserted or rewritten whole by the edit, so their
	// previous ranges cannot be trusted; the first line at or after it that
	// keeps its last range unchanged ends the recoloring
	void recolorize_from (int line, int stable_from = -1);

	// Widen longest_expanded to the given tab width, re-measuring the loaded
	// content when the width differs from the one it was measured with
	void set_tab_width (int tab_width);

	// If more data should be loaded for the given visible top line,
	// load the next chunk. Safe to call every redraw.
	void ensure_loaded (int top_line, int visible_height);

	// Load the whole remaining content of the file: saving and the search
	// need all the lines, not just the visible ones
	void load_all ();

	// Save the current content of the file: the remaining content is
	// loaded first, then the lines are written with their own newlines,
	// the BOM of the source file (if any) is preserved. Returns true on
	// success
	bool save ();

	// Save the current content of the file to the given path: a missing
	// file is created, an existing one is replaced. The file itself keeps
	// its own path and state; returns true on success
	bool save_as (const std::wstring &new_path);

	// Reinterpret the file bytes in the given code page without writing the
	// file. Without unsaved changes the bytes are read back from disk, so a
	// later switch always starts from the same original representation. With
	// unsaved changes the current content is first serialized in the current
	// encoding, then decoded as the new one. Returns false when the code page
	// is not supported or the file cannot be read
	bool reinterpret_encoding (int code_page, bool encode_current_content);

	// Change the encoding of the content without writing the file: the text
	// is encoded in the given code page and decoded back, so the characters
	// the code page cannot represent are lost. The internal text is otherwise
	// unchanged. Binary and unsupported code pages are rejected
	bool change_encoding (int code_page);

private:
	// Set the encoding fields from the stored code page; false for an
	// unsupported value
	bool set_encoding_value (int code_page);

	// Serialize the loaded lines in the current encoding, including the BOM
	// the file is saved with
	std::string serialize_content () const;

	// Rebuild the lines from the exact bytes of the whole file in the
	// current encoding, detecting the BOM of it
	void rebuild_from_source (std::string source);

	// Determine the newline of the file from the beginning of its content
	void detect_newline (const std::string &raw);

	void load_more ();
};

}
