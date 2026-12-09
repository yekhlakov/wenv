#include <algorithm>
#include <array>
#include <iterator>
#include <string>
#include "../../Context.h"
#include "../../maxy/strings.h"
#include "File.h"

namespace Wenv::Apps
{

static constexpr std::uint64_t ONE_MB = 1024 * 1024;

// Append the lines contained in the raw chunk to the lines, continuing the
// given partial line; the trailing partial line (without a newline) is left
// in cur. Each complete line keeps the newline it was followed by. A
// carriage return at the very end of the chunk is kept in cur when more
// data may follow, since it may be the first byte of a newline spanning
// the chunk boundary; a carriage return not followed by a newline is
// dropped
static void split_lines (std::list<FileLine> &lines, const std::string &raw, std::string &cur, bool more_to_come)
{
	for (size_t i = 0; i < raw.size (); )
	{
		auto c = raw[i];

		if (c == '\r' && i + 1 < raw.size () && raw[i + 1] == '\n')
		{
			lines.push_back ({ cur, "\r\n" });
			cur.clear ();
			i += 2;
		}
		else if (c == '\n')
		{
			lines.push_back ({ cur, "\n" });
			cur.clear ();
			i++;
		}
		else
		{
			if (c != '\r')
			{
				cur += c;
			}

			i++;
		}
	}

	if (more_to_come && !raw.empty () && raw.back () == '\r')
	{
		cur += '\r';
	}
}

std::pair<std::wstring, std::vector<std::pair<int, int>>> expand_tabs (const std::string &line, int tab_width)
{
	auto wide = maxy::strings::utf8towchar (line);
	std::wstring out;
	std::vector<std::pair<int, int>> tab_spans;
	int col = 0;

	for (auto ch : wide)
	{
		if (ch == L'\t')
		{
			int spaces = tab_width - (col % tab_width);
			int pos = (int) out.size ();
			out.append (spaces, L' ');
			tab_spans.push_back ({ pos, spaces });
			col += spaces;
		}
		else
		{
			out += ch;
			col++;
		}
	}

	return { out, tab_spans };
}

int utf8_char_length (char lead)
{
	auto b = (unsigned char) lead;

	if ((b & 0xE0) == 0xC0)
	{
		return 2;
	}

	if ((b & 0xF0) == 0xE0)
	{
		return 3;
	}

	if ((b & 0xF8) == 0xF0)
	{
		return 4;
	}

	return 1;
}

int utf8_next_pos (const std::string &raw, int pos)
{
	auto len = (int) raw.size ();

	if (pos < 0)
	{
		return 0;
	}

	if (pos >= len)
	{
		return len;
	}

	auto step = utf8_char_length (raw[pos]);

	if (pos + step > len)
	{
		return len;
	}

	return pos + step;
}

int utf8_prev_pos (const std::string &raw, int pos)
{
	if (pos <= 0)
	{
		return 0;
	}

	auto index = pos - 1;

	// Skip continuation bytes (10xxxxxx)
	while (index > 0 && ((unsigned char) raw[index] & 0xC0) == 0x80)
	{
		index--;
	}

	return index;
}

// Convert a whole sequence with Win32. An empty result means the source could
// not be converted (or was empty)
std::wstring decode_multibyte (const std::string &bytes, UINT code_page, DWORD flags)
{
	if (bytes.empty ())
	{
		return {};
	}

	auto length = MultiByteToWideChar (code_page, flags, bytes.data (), (int) bytes.size (), nullptr, 0);
	if (length <= 0)
	{
		return {};
	}

	std::wstring wide ((size_t) length, L'\0');
	MultiByteToWideChar (code_page, flags, bytes.data (), (int) bytes.size (), wide.data (), length);

	return wide;
}

static std::string encode_multibyte (const std::wstring &wide, UINT code_page)
{
	if (wide.empty ())
	{
		return {};
	}

	auto length = WideCharToMultiByte (code_page, 0, wide.data (), (int) wide.size (), nullptr, 0, nullptr, nullptr);
	if (length <= 0)
	{
		return {};
	}

	std::string bytes ((size_t) length, '\0');
	WideCharToMultiByte (code_page, 0, wide.data (), (int) wide.size (), bytes.data (), length, nullptr, nullptr);

	return bytes;
}

// Whether the value can be used as a file encoding: UTF-8, either UTF-16
// byte order, binary, or a code page installed in Windows
static bool is_supported_code_page (int code_page)
{
	return code_page == 65001 || code_page == 1200 || code_page == 1201 || code_page == -1
		|| (code_page > 0 && IsValidCodePage ((UINT) code_page) != FALSE);
}

// On Windows a wchar_t is one UTF-16 code unit, so UTF-16 needs no Win32
// conversion: the code units are copied, swapping the bytes of the big endian
// flavor
std::wstring utf16_to_wide (const std::string &raw, bool be)
{
	std::wstring wide;
	wide.reserve (raw.size () / 2);

	for (size_t i = 0; i + 1 < raw.size (); i += 2)
	{
		auto lo = (unsigned char) raw[i];
		auto hi = (unsigned char) raw[i + 1];
		wide += (wchar_t) (be ? (lo << 8) | hi : (hi << 8) | lo);
	}

	return wide;
}

static std::string wide_to_utf16 (const std::wstring &wide, bool be)
{
	std::string raw;
	raw.reserve (wide.size () * 2);

	for (wchar_t ch : wide)
	{
		auto unit = (unsigned int) ch;

		if (be)
		{
			raw += (char) (unit >> 8);
			raw += (char) (unit & 0xFF);
		}
		else
		{
			raw += (char) (unit & 0xFF);
			raw += (char) (unit >> 8);
		}
	}

	return raw;
}

// Binary content is exposed as one character per byte, so every byte can be
// displayed, edited and written back unchanged
std::string binary_to_utf8 (const std::string &raw)
{
	std::wstring wide;

	for (unsigned char b : raw)
	{
		wide += (wchar_t) b;
	}

	return encode_multibyte (wide, CP_UTF8);
}

static std::string utf8_to_binary (const std::string &utf8)
{
	auto wide = decode_multibyte (utf8, CP_UTF8);
	std::string raw;
	raw.reserve (wide.size ());

	for (wchar_t ch : wide)
	{
		raw += (char) (ch <= 0xFF ? ch : L'?');
	}

	return raw;
}

// The BOM decides for UTF-16, otherwise the first hundred bytes must be valid
// UTF-8 and contain no zero bytes for the file to be treated as text
static FileEncoding detect_encoding (const std::string &raw, bool &utf16_be)
{
	if (raw.size () >= 3
		&& (unsigned char) raw[0] == 0xEF
		&& (unsigned char) raw[1] == 0xBB
		&& (unsigned char) raw[2] == 0xBF)
	{
		return FileEncoding::utf8;
	}

	if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFF && (unsigned char) raw[1] == 0xFE)
	{
		utf16_be = false;
		return FileEncoding::utf16;
	}

	if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFE && (unsigned char) raw[1] == 0xFF)
	{
		utf16_be = true;
		return FileEncoding::utf16;
	}

	auto sample = raw.substr (0, min ((size_t) 100, raw.size ()));
	if (sample.find ('\0') != std::string::npos)
	{
		return FileEncoding::binary;
	}

	// A UTF-8 sequence cut in half by the end of the sample is not an
	// invalid sequence, so the incomplete tail is left out of the check
	auto end = sample.size ();
	auto start = end;

	while (start > 0 && ((unsigned char) sample[start - 1] & 0xC0) == 0x80)
	{
		start--;
	}

	// The last byte can itself be the beginning of an incomplete sequence
	if (start == end && end > 0)
	{
		start = end - 1;
	}

	if (start + (size_t) utf8_char_length (sample[start]) > end)
	{
		end = start;
	}

	auto length = MultiByteToWideChar (CP_UTF8, MB_ERR_INVALID_CHARS, sample.data (), (int) end, nullptr, 0);

	return length > 0 ? FileEncoding::utf8 : FileEncoding::binary;
}

int * get_tab_width (::Wenv::Context *persistent_context)
{
	auto tab_width = persistent_context->get<int> ("tab-width", [] () { return new int { 4 }; });

	// A width outside the 1..9 range the display assumes would break the tab
	// expansion, so a stale or damaged stored value is clamped
	*tab_width = std::clamp (*tab_width, 1, 9);

	return tab_width;
}

void cycle_tab_width (::Wenv::Context *persistent_context)
{
	// The widths the file editor cycles through
	static const std::array<int, 3> widths { 4, 8, 2 };

	auto tab_width = get_tab_width (persistent_context);
	auto current = std::find (widths.begin (), widths.end (), *tab_width) - widths.begin ();

	*tab_width = widths[(current + 1) % widths.size ()];
}

int file_line_length (File *file, int line)
{
	if (file == nullptr || line < 0 || line >= (int) file->lines.size ())
	{
		return 0;
	}

	auto it = file->lines.begin ();
	std::advance (it, line);

	return (int) it->raw_data.size ();
}

int file_line_display_pos (File *file, int line, int pos, int tab_width)
{
	// A position on a line that is not in the file (beyond its end) has no
	// tab expansion to account for; a negative position is clamped to zero
	if (file == nullptr || line < 0 || line >= (int) file->lines.size () || pos <= 0)
	{
		return max (pos, 0);
	}

	auto it = file->lines.begin ();
	std::advance (it, line);

	// The display width of the tab-expanded part of the line before the
	// position, so a tab under the position is displayed at the beginning
	// of its expansion; the positions beyond the line end occupy one cell each
	auto raw_len = (int) it->raw_data.size ();
	auto within = min (pos, raw_len);

	return (int) expand_tabs (it->raw_data.substr (0, within), tab_width).first.size ()
		+ max (0, pos - raw_len);
}

int file_line_raw_pos (File *file, int line, int display_pos, int tab_width)
{
	// A display position on a line that is not in the file (beyond its end)
	// has no tab expansion to account for; a negative display position is
	// clamped to zero
	if (file == nullptr || line < 0 || line >= (int) file->lines.size () || display_pos <= 0)
	{
		return max (display_pos, 0);
	}

	auto it = file->lines.begin ();
	std::advance (it, line);

	auto &raw = it->raw_data;
	auto raw_len = (int) raw.size ();

	// Walk the line counting the display position of each character: the
	// result is the largest raw position displayed not past the given
	// display position, so a tab spanning the display position is taken at
	// its beginning
	auto pos = 0;
	auto col = 0;

	while (pos < raw_len)
	{
		auto ch = raw[pos];
		auto width = ch == '\t' ? tab_width - (col % tab_width) : 1;

		// The character starts past the display position
		if (col + width > display_pos)
		{
			break;
		}

		col += width;
		pos += utf8_char_length (ch);
	}

	// The display positions past the line end occupy one cell each, so the
	// raw position overshoots the line by the same number of cells
	if (pos >= raw_len && col < display_pos)
	{
		pos += display_pos - col;
	}

	return pos;
}

File::File (const std::wstring &file_path, ::Wenv::Context *persistent_context)
	: path { file_path }
{
	// The colorizer of the file follows its extension; the content of a file
	// with no registered extension stays uncolored
	colorizer = Colorizers::colorizer_for_path (path);

	handle = CreateFileW (
		path.c_str (),
		GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr
	);

	if (handle == INVALID_HANDLE_VALUE)
	{
		// A file that does not exist yet is opened as a new empty one, so
		// the editor can create it on save; the other failures leave the
		// file simply not loaded
		auto error = GetLastError ();

		if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
		{
			fully_loaded = true;
		}

		return;
	}

	LARGE_INTEGER size;
	if (!GetFileSizeEx (handle, &size))
	{
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	total_size = (std::uint64_t) size.QuadPart;

	// Determine how much to read initially
	auto initial_read = total_size <= ONE_MB ? total_size : ONE_MB;
	if (initial_read == 0)
	{
		fully_loaded = true;
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	// Read the first chunk
	std::string raw ((size_t) initial_read, '\0');
	DWORD actually_read { 0 };
	if (!ReadFile (handle, raw.data (), (DWORD) initial_read, &actually_read, nullptr) || actually_read == 0)
	{
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	raw.resize (actually_read);

	// The encoding found on disk is remembered per file; a stored choice
	// takes precedence, so the file keeps its encoding between sessions. The
	// old values 0, 1 and 2 keep their original meaning; the newer values are
	// code pages (65001 for UTF-8, 1200/1201 for UTF-16, -1 for binary)
	encoding = detect_encoding (raw, utf16_be);
	if (persistent_context != nullptr)
	{
		auto key = std::string { "encoding:" } + maxy::strings::wchartoutf8 (path);
		auto stored = persistent_context->get<int> (key, [this] () { return new int { get_code_page () }; });

		if (*stored == 0)
		{
			encoding = FileEncoding::utf8;
		}
		else if (*stored == 1)
		{
			// The byte order detected from the BOM is kept for the old value
			encoding = FileEncoding::utf16;
		}
		else if (*stored == 2)
		{
			encoding = FileEncoding::binary;
		}
		else if (!set_encoding_value (*stored))
		{
			// A damaged value falls back to the encoding found on disk
			*stored = get_code_page ();
		}
	}

	// Strip the BOM of the source encoding, if any. A binary file keeps all
	// its bytes, including a BOM-looking beginning; a code page file keeps
	// the beginning as data too, since those bytes are characters in it
	if (encoding == FileEncoding::utf8)
	{
		if (raw.size () >= 3
			&& (unsigned char) raw[0] == 0xEF
			&& (unsigned char) raw[1] == 0xBB
			&& (unsigned char) raw[2] == 0xBF)
		{
			bom_offset = 3;
		}
	}
	else if (encoding == FileEncoding::utf16)
	{
		if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFF && (unsigned char) raw[1] == 0xFE)
		{
			bom_offset = 2;
			utf16_be = false;
		}
		else if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFE && (unsigned char) raw[1] == 0xFF)
		{
			bom_offset = 2;
			utf16_be = true;
		}
	}

	if (bom_offset > 0)
	{
		raw.erase (0, bom_offset);
	}

	// The number of raw bytes consumed from the file for the loaded content
	bytes_read = actually_read - bom_offset;

	if (encoding == FileEncoding::utf8)
	{
		// UTF-8 is kept as read and can be loaded in chunks on demand
		detect_newline (raw);

		std::string cur;
		split_lines (lines, raw, cur, bytes_read + bom_offset < total_size);

		lines.push_back ({ cur });

		for (auto &l : lines)
		{
			measure (l);
		}

		if (total_size <= ONE_MB)
		{
			fully_loaded = true;
			CloseHandle (handle);
			handle = INVALID_HANDLE_VALUE;
		}

		reset_colorization ();

		return;
	}

	// The other encodings are converted as a whole: a chunk boundary could
	// otherwise fall in the middle of a UTF-16 character
	while (bytes_read + bom_offset < total_size)
	{
		auto chunk_size = (size_t) min (total_size - bytes_read - bom_offset, ONE_MB);
		std::string next (chunk_size, '\0');
		DWORD got { 0 };

		if (!ReadFile (handle, next.data (), (DWORD) chunk_size, &got, nullptr) || got == 0)
		{
			break;
		}

		next.resize (got);
		raw += next;
		bytes_read += got;
	}

	CloseHandle (handle);
	handle = INVALID_HANDLE_VALUE;
	fully_loaded = true;

	// The editor works with UTF-8, whatever the encoding of the file
	std::string utf8;

	if (encoding == FileEncoding::utf16)
	{
		utf8 = encode_multibyte (utf16_to_wide (raw, utf16_be), CP_UTF8);
	}
	else if (encoding == FileEncoding::code_page)
	{
		auto wide = decode_multibyte (raw, (UINT) encoding_code_page);

		// A code page that cannot decode the bytes leaves them as characters
		utf8 = wide.empty () && !raw.empty ()
			? binary_to_utf8 (raw)
			: encode_multibyte (wide, CP_UTF8);
	}
	else
	{
		utf8 = binary_to_utf8 (raw);
	}

	detect_newline (utf8);

	std::string cur;
	split_lines (lines, utf8, cur, false);

	lines.push_back ({ cur });

	for (auto &l : lines)
	{
		measure (l);
	}

	reset_colorization ();
}

void File::colorize_line (FileLine &line, const Colorizers::ColorRange *previous_range)
{
	line.ranges.clear ();

	if (colorizer != nullptr)
	{
		line.ranges = colorizer->colorize (line.raw_data, previous_range);
	}
}

void File::colorize_lines (std::size_t start)
{
	auto it = lines.begin ();
	std::advance (it, min (start, lines.size ()));

	for (; it != lines.end (); ++it)
	{
		// A trailing line that is still being read is colorized only once
		// the rest of it has been loaded: the colorizer follows the lines
		// in the order of the file
		if (fully_loaded || !it->newline.empty ())
		{
			// The last range of the previous line tells whether a range
			// continues onto this one
			const Colorizers::ColorRange *previous_range = nullptr;

			if (it != lines.begin ())
			{
				auto &previous_ranges = std::prev (it)->ranges;

				if (!previous_ranges.empty ())
				{
					previous_range = &previous_ranges.back ();
				}
			}

			colorize_line (*it, previous_range);
		}
	}
}

void File::reset_colorization ()
{
	if (colorizer != nullptr)
	{
		colorizer->reset ();
	}

	colorize_lines (0);
}

// Whether two ranges leave the following line with the same colorization: the
// continuation flag, the type and the color are all the next line depends on
static bool same_range_tail (const Colorizers::ColorRange &a, const Colorizers::ColorRange &b)
{
	return a.continues_to_next == b.continues_to_next
		&& a.type == b.type
		&& a.color == b.color;
}

void File::recolorize_from (int line, int stable_from)
{
	if (colorizer == nullptr || line < 0 || line >= (int) lines.size ())
	{
		return;
	}

	// A caller that does not name the first unchanged line marks them all as
	// rewritten: the recoloring then stops at the first line keeping its tail
	if (stable_from < line)
	{
		stable_from = line;
	}

	auto it = lines.begin ();
	std::advance (it, line);

	// The tail the line preceding the recolored one leaves for it
	const Colorizers::ColorRange *previous_range = nullptr;

	if (it != lines.begin ())
	{
		auto &previous_ranges = std::prev (it)->ranges;

		if (!previous_ranges.empty ())
		{
			previous_range = &previous_ranges.back ();
		}
	}

	for (auto index = line; it != lines.end (); ++it, ++index)
	{
		// The tail of the line as it was colorized before the edit
		auto had_tail = !it->ranges.empty ();
		Colorizers::ColorRange old_tail;

		if (had_tail)
		{
			old_tail = it->ranges.back ();
		}

		colorize_line (*it, previous_range);

		auto has_tail = !it->ranges.empty ();

		// The next line depends only on the tail of this one, so the
		// recolorization stops as soon as the tail stays the same
		auto unchanged = had_tail == has_tail
			&& (!has_tail || same_range_tail (old_tail, it->ranges.back ()));

		previous_range = has_tail ? &it->ranges.back () : nullptr;

		// The lines the edit inserted or rewrote whole have to reach the
		// first line whose previous colorization is still meaningful
		if (index >= stable_from && unchanged)
		{
			break;
		}
	}
}

File::~File ()
{
	if (handle != INVALID_HANDLE_VALUE)
	{
		CloseHandle (handle);
	}
}

int File::get_code_page () const
{
	if (encoding == FileEncoding::utf8)
	{
		return 65001;
	}

	if (encoding == FileEncoding::utf16)
	{
		return utf16_be ? 1201 : 1200;
	}

	if (encoding == FileEncoding::binary)
	{
		return -1;
	}

	return encoding_code_page;
}

bool File::set_encoding_value (int code_page)
{
	if (!is_supported_code_page (code_page))
	{
		return false;
	}

	if (code_page == 65001)
	{
		encoding = FileEncoding::utf8;
		encoding_code_page = 0;
		return true;
	}

	if (code_page == 1200 || code_page == 1201)
	{
		encoding = FileEncoding::utf16;
		utf16_be = code_page == 1201;
		encoding_code_page = 0;
		return true;
	}

	if (code_page == -1)
	{
		encoding = FileEncoding::binary;
		encoding_code_page = 0;
		return true;
	}

	encoding = FileEncoding::code_page;
	encoding_code_page = code_page;
	return true;
}

void File::begin_raw_editing ()
{
	if (raw_editing)
	{
		return;
	}

	// The current content is serialized into the byte buffer, which becomes
	// the authoritative content while the raw editing is on
	load_all ();
	raw_data = serialize_content ();
	raw_editing = true;
}

void File::end_raw_editing ()
{
	if (!raw_editing)
	{
		return;
	}

	// The edited bytes are decoded back into the text lines; the raw buffer
	// is dropped and the file size follows the edited content
	auto source = std::move (raw_data);
	auto size = source.size ();

	raw_data.clear ();
	raw_editing = false;

	rebuild_from_source (std::move (source));

	total_size = size;
}

std::string File::encode_text (const std::wstring &text) const
{
	if (text.empty ())
	{
		return {};
	}

	// The text input is encoded in the same encoding the file is saved with
	if (encoding == FileEncoding::utf16)
	{
		return wide_to_utf16 (text, utf16_be);
	}

	if (encoding == FileEncoding::binary)
	{
		// A binary character is a single byte; the one that does not fit
		// into a byte becomes the question mark, as the lossy conversion
		// of the other encodings does
		std::string raw;

		for (auto ch : text)
		{
			raw += (char) (ch <= 0xFF ? ch : L'?');
		}

		return raw;
	}

	if (encoding == FileEncoding::utf8)
	{
		return encode_multibyte (text, CP_UTF8);
	}

	return encode_multibyte (text, (UINT) encoding_code_page);
}

std::string File::serialize_content () const
{
	// The lines are kept as UTF-8 by the editor; they are joined with their
	// own newlines, so the pre-existing lines keep the newline they had
	std::string utf8;

	for (auto &l : lines)
	{
		utf8 += l.raw_data;
		utf8 += l.newline;
	}

	if (encoding == FileEncoding::utf16)
	{
		auto wide = decode_multibyte (utf8, CP_UTF8);
		auto content = utf16_be ? std::string { "\xFE\xFF" } : std::string { "\xFF\xFE" };
		content += wide_to_utf16 (wide, utf16_be);
		return content;
	}

	if (encoding == FileEncoding::binary)
	{
		return utf8_to_binary (utf8);
	}

	if (encoding == FileEncoding::code_page)
	{
		return encode_multibyte (decode_multibyte (utf8, CP_UTF8), (UINT) encoding_code_page);
	}

	auto content = utf8;

	if (bom_offset > 0)
	{
		content = std::string { "\xEF\xBB\xBF" } + content;
	}

	return content;
}

bool File::change_encoding (int code_page)
{
	// Binary has no text form to convert to and is not offered as a change
	// target; a code page Windows cannot use is refused before any state is
	// touched
	if (code_page == -1 || !is_supported_code_page (code_page))
	{
		return false;
	}

	// While the raw editing is on, the byte buffer is the content and the
	// text lines are stale: the buffer is decoded and encoded as a whole
	if (raw_editing)
	{
		auto was_utf8 = encoding == FileEncoding::utf8;
		auto old_bom_offset = bom_offset;

		// The payload without the byte order mark the raw content starts
		// with
		std::string payload = raw_data;

		if (encoding == FileEncoding::utf8 && bom_offset > 0
			&& payload.size () >= 3
			&& (unsigned char) payload[0] == 0xEF
			&& (unsigned char) payload[1] == 0xBB
			&& (unsigned char) payload[2] == 0xBF)
		{
			payload.erase (0, 3);
		}
		else if (encoding == FileEncoding::utf16 && payload.size () >= 2
			&& (((unsigned char) payload[0] == 0xFF && (unsigned char) payload[1] == 0xFE)
				|| ((unsigned char) payload[0] == 0xFE && (unsigned char) payload[1] == 0xFF)))
		{
			payload.erase (0, 2);
		}

		// The current bytes decoded to text in the current encoding
		std::wstring wide;

		if (encoding == FileEncoding::binary)
		{
			for (auto byte : payload)
			{
				wide += (wchar_t) (unsigned char) byte;
			}
		}
		else if (encoding == FileEncoding::utf16)
		{
			wide = utf16_to_wide (payload, utf16_be);
		}
		else
		{
			auto cp = encoding == FileEncoding::utf8 ? CP_UTF8 : (UINT) encoding_code_page;
			wide = decode_multibyte (payload, cp);
		}

		// The text encoded in the selected encoding, with the byte order
		// mark the encoding is saved with
		std::string content;

		if (code_page == 1200 || code_page == 1201)
		{
			content = code_page == 1201 ? std::string { "\xFE\xFF" } : std::string { "\xFF\xFE" };
			content += wide_to_utf16 (wide, code_page == 1201);
		}
		else
		{
			content = encode_multibyte (wide, (UINT) code_page);
		}

		set_encoding_value (code_page);

		if (encoding == FileEncoding::utf8)
		{
			bom_offset = was_utf8 ? old_bom_offset : 0;

			if (bom_offset > 0)
			{
				content = std::string { "\xEF\xBB\xBF" } + content;
			}
		}
		else if (encoding == FileEncoding::utf16)
		{
			bom_offset = 2;
		}
		else
		{
			bom_offset = 0;
		}

		raw_data = std::move (content);
		total_size = raw_data.size ();

		// The decoded lines follow the converted content, even though the
		// hex editing keeps working with the bytes
		rebuild_from_source (raw_data);

		return true;
	}

	// The BOM the UTF-8 content is saved with must not change because of the
	// conversion itself
	auto was_utf8 = encoding == FileEncoding::utf8;
	auto old_bom_offset = bom_offset;

	// The whole text must be present, since every line is transcoded below
	load_all ();

	for (auto &line : lines)
	{
		if (line.raw_data.empty ())
		{
			continue;
		}

		// The internal text is UTF-8: it is decoded to the wide form, encoded
		// in the selected code page and decoded back. This is where the
		// characters the code page cannot represent are lost
		auto wide = decode_multibyte (line.raw_data, CP_UTF8);
		auto encoded = code_page == 1200 || code_page == 1201
			? wide_to_utf16 (wide, code_page == 1201)
			: encode_multibyte (wide, (UINT) code_page);
		auto decoded = code_page == 1200 || code_page == 1201
			? utf16_to_wide (encoded, code_page == 1201)
			: decode_multibyte (encoded, (UINT) code_page);

		line.raw_data = encode_multibyte (decoded, CP_UTF8);
	}

	// The content now belongs to the selected encoding
	set_encoding_value (code_page);

	// A UTF-8 BOM survives only when the file was already UTF-8; UTF-16 gets
	// its BOM on saving and a code page file has none
	if (encoding == FileEncoding::utf8)
	{
		bom_offset = was_utf8 ? old_bom_offset : 0;
	}
	else if (encoding == FileEncoding::utf16)
	{
		bom_offset = 2;
	}
	else
	{
		bom_offset = 0;
	}

	// The text may have become shorter or wider, so the tab-expanded width of
	// every line is measured again
	longest_expanded = 0;

	for (auto &line : lines)
	{
		measure (line);
	}

	// The transcoded text is colorized again by the colorizer of the file
	reset_colorization ();

	return true;
}

bool File::reinterpret_encoding (int code_page, bool encode_current_content)
{
	// The new encoding must be supported before any state is changed
	auto old_encoding = encoding;
	auto old_utf16_be = utf16_be;
	auto old_code_page = encoding_code_page;
	auto old_bom_offset = bom_offset;

	auto restore = [&] ()
	{
		encoding = old_encoding;
		utf16_be = old_utf16_be;
		encoding_code_page = old_code_page;
		bom_offset = old_bom_offset;
	};

	if (!set_encoding_value (code_page))
	{
		return false;
	}

	// The bytes the new encoding is applied to: the current content encoded
	// in the previous encoding when there are unsaved changes, the original
	// file bytes otherwise
	std::string source;

	if (encode_current_content)
	{
		if (raw_editing)
		{
			// The raw buffer already holds the bytes of the current
			// content in the current encoding
			source = raw_data;
			set_encoding_value (code_page);
		}
		else
		{
			encoding = old_encoding;
			utf16_be = old_utf16_be;
			encoding_code_page = old_code_page;
			bom_offset = old_bom_offset;

			load_all ();
			source = serialize_content ();

			set_encoding_value (code_page);
		}
	}
	else
	{
		auto read_handle = CreateFileW (
			path.c_str (),
			GENERIC_READ,
			FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
			nullptr,
			OPEN_EXISTING,
			FILE_ATTRIBUTE_NORMAL,
			nullptr
		);

		if (read_handle == INVALID_HANDLE_VALUE)
		{
			auto error = GetLastError ();

			if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
			{
				restore ();
				return false;
			}
		}
		else
		{
			std::array<char, 65536> chunk {};

			while (true)
			{
				DWORD got = 0;

				if (!ReadFile (read_handle, chunk.data (), (DWORD) chunk.size (), &got, nullptr))
				{
					CloseHandle (read_handle);
					restore ();
					return false;
				}

				if (got == 0)
				{
					break;
				}

				source.append (chunk.data (), got);
			}

			CloseHandle (read_handle);
		}
	}

	// The new source is decoded into the UTF-8 representation the editor uses
	if (raw_editing)
	{
		// The same bytes are interpreted in the new encoding, so the raw
		// buffer keeps them; only the decoded lines and the BOM change
		raw_data = source;
		total_size = source.size ();
	}

	rebuild_from_source (std::move (source));

	return true;
}

void File::rebuild_from_source (std::string source)
{
	// The BOM is stripped only when it belongs to the selected encoding; a
	// code page or the binary mode keeps every byte as data
	bom_offset = 0;

	if (encoding == FileEncoding::utf8)
	{
		if (source.size () >= 3
			&& (unsigned char) source[0] == 0xEF
			&& (unsigned char) source[1] == 0xBB
			&& (unsigned char) source[2] == 0xBF)
		{
			bom_offset = 3;
			source.erase (0, 3);
		}
	}
	else if (encoding == FileEncoding::utf16)
	{
		if (source.size () >= 2 && (unsigned char) source[0] == 0xFF && (unsigned char) source[1] == 0xFE)
		{
			utf16_be = false;
			bom_offset = 2;
			source.erase (0, 2);
		}
		else if (source.size () >= 2 && (unsigned char) source[0] == 0xFE && (unsigned char) source[1] == 0xFF)
		{
			utf16_be = true;
			bom_offset = 2;
			source.erase (0, 2);
		}
	}

	// The source is decoded into the UTF-8 representation the editor uses
	std::string utf8;

	if (encoding == FileEncoding::binary)
	{
		utf8 = binary_to_utf8 (source);
	}
	else if (encoding == FileEncoding::utf16)
	{
		utf8 = encode_multibyte (utf16_to_wide (source, utf16_be), CP_UTF8);
	}
	else
	{
		auto cp = encoding == FileEncoding::utf8 ? CP_UTF8 : (UINT) encoding_code_page;
		auto wide = decode_multibyte (source, cp);

		// A code page that cannot decode the bytes keeps them as characters
		utf8 = wide.empty () && !source.empty ()
			? binary_to_utf8 (source)
			: encode_multibyte (wide, CP_UTF8);
	}

	detect_newline (utf8);

	lines.clear ();
	longest_expanded = 0;

	std::string cur;
	split_lines (lines, utf8, cur, false);
	lines.push_back ({ cur });

	for (auto &l : lines)
	{
		measure (l);
	}

	// The whole file is represented by the decoded content now
	if (handle != INVALID_HANDLE_VALUE)
	{
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
	}

	fully_loaded = true;
	bytes_read = source.size ();

	reset_colorization ();
}

void File::detect_newline (const std::string &raw)
{
	// The beginning of the content the detection runs on
	auto sample_size = min ((int) raw.size (), 1024);

	// The counts of the newline kinds found; the scanning stops when the
	// sample is exhausted or enough newlines are found
	int crlf = 0;
	int lf = 0;
	int found = 0;

	for (int i = 0; i < sample_size && found < 5; i++)
	{
		if (raw[i] == '\r' && i + 1 < sample_size && raw[i + 1] == '\n')
		{
			crlf++;
			found++;
			i++;
		}
		else if (raw[i] == '\n')
		{
			lf++;
			found++;
		}
	}

	// The most common kind wins, a tie defaults to the Windows CRLF
	newline = crlf >= lf ? "\r\n" : "\n";
}

void File::set_tab_width (int tab_width)
{
	if (tab_width == measured_tab_width)
	{
		return;
	}

	measured_tab_width = tab_width;

	// The expanded width of the content depends on the tab width, so the
	// already loaded lines must be measured again from scratch
	longest_expanded = 0;

	for (auto &l : lines)
	{
		measure (l);
	}
}

void File::measure (const FileLine &line)
{
	longest_expanded = max (longest_expanded, expand_tabs (line.raw_data, measured_tab_width).first.size ());
}

void File::ensure_loaded (int top_line, int visible_height)
{
	if (fully_loaded)
	{
		return;
	}

	// Load more when the viewport reaches near the end of loaded content
	if (top_line + visible_height >= (int) lines.size ())
	{
		load_more ();
	}
}

void File::load_more ()
{
	if (fully_loaded || handle == INVALID_HANDLE_VALUE)
	{
		return;
	}

	// How many bytes remain in the file
	auto remaining = total_size - bytes_read - bom_offset;
	if (remaining == 0)
	{
		fully_loaded = true;
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	auto chunk_size = remaining < ONE_MB ? remaining : ONE_MB;

	std::string raw ((size_t) chunk_size, '\0');
	DWORD actually_read { 0 };

	// Seek to the correct position (past BOM + already read content)
	LARGE_INTEGER offset;
	offset.QuadPart = (LONGLONG) (bytes_read + bom_offset);
	if (!SetFilePointerEx (handle, offset, nullptr, FILE_BEGIN))
	{
		fully_loaded = true;
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	if (!ReadFile (handle, raw.data (), (DWORD) chunk_size, &actually_read, nullptr) || actually_read == 0)
	{
		fully_loaded = true;
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
		return;
	}

	raw.resize (actually_read);
	bytes_read += actually_read;

	// Extract the trailing partial line of the already loaded content and
	// let it be completed by the new chunk
	std::string cur;
	if (!lines.empty ())
	{
		cur = lines.back ().raw_data;
		lines.pop_back ();
	}

	// The index of the first newly pushed line
	auto new_start = (int) lines.size ();

	split_lines (lines, raw, cur, bytes_read + bom_offset < total_size);

	lines.push_back ({ cur });

	// The already loaded lines keep their expanded width in longest_expanded;
	// only the new lines must be measured
	auto it = lines.begin ();
	std::advance (it, new_start);
	for (; it != lines.end (); ++it)
	{
		measure (*it);
	}

	// If we have read everything, finalize
	if (bytes_read + bom_offset >= total_size)
	{
		fully_loaded = true;
		CloseHandle (handle);
		handle = INVALID_HANDLE_VALUE;
	}

	// The new lines reach the colorizer in file order; the trailing line is
	// colorized now only when the whole file has been read
	colorize_lines ((std::size_t) new_start);
}

void File::load_all ()
{
	while (!fully_loaded)
	{
		load_more ();
	}
}

// Write the given content to the file at the given path, replacing the
// previous content; a missing file is created. Returns true on success
static bool write_content (const std::wstring &path, const std::string &content)
{
	auto write_handle = CreateFileW (
		path.c_str (),
		GENERIC_WRITE,
		FILE_SHARE_READ,
		nullptr,
		CREATE_ALWAYS,
		FILE_ATTRIBUTE_NORMAL,
		nullptr
	);

	if (write_handle == INVALID_HANDLE_VALUE)
	{
		return false;
	}

	DWORD written = 0;
	auto ok = WriteFile (write_handle, content.data (), (DWORD) content.size (), &written, nullptr)
		&& written == content.size ();

	CloseHandle (write_handle);

	return ok;
}

bool File::save ()
{
	// The content that is written: the edited raw bytes while the raw
	// editing is on, the serialized lines otherwise
	std::string content;

	if (raw_editing)
	{
		content = raw_data;
	}
	else
	{
		// The whole content is needed for the reconstruction
		load_all ();
		content = serialize_content ();
	}

	if (!write_content (path, content))
	{
		return false;
	}

	// The file on disk now matches the current content
	total_size = content.size ();

	return true;
}

bool File::save_as (const std::wstring &new_path)
{
	// The content is written in the encoding the file was opened with; the
	// file this object works with is left alone
	std::string content;

	if (raw_editing)
	{
		content = raw_data;
	}
	else
	{
		// The whole content is needed for the reconstruction
		load_all ();
		content = serialize_content ();
	}

	return write_content (new_path, content);
}

}
