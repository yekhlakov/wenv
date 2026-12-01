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
static std::wstring decode_multibyte (const std::string &bytes, UINT code_page, DWORD flags = 0)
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

// On Windows a wchar_t is one UTF-16 code unit, so UTF-16 needs no Win32
// conversion: the code units are copied, swapping the bytes of the big endian
// flavor
static std::wstring utf16_to_wide (const std::string &raw, bool be)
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
static std::string binary_to_utf8 (const std::string &raw)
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
	// takes precedence, so the file keeps its encoding between sessions
	encoding = detect_encoding (raw, utf16_be);

	if (persistent_context != nullptr)
	{
		auto key = std::string { "encoding:" } + maxy::strings::wchartoutf8 (path);
		auto stored = persistent_context->get<int> (key, [this] () { return new int { (int) encoding }; });

		*stored = std::clamp (*stored, 0, 2);
		encoding = (FileEncoding) *stored;
	}

	// Strip the BOM of the source file, if any. A binary file keeps all its
	// bytes, including a BOM-looking beginning
	if (encoding != FileEncoding::binary)
	{
		if (raw.size () >= 3
			&& (unsigned char) raw[0] == 0xEF
			&& (unsigned char) raw[1] == 0xBB
			&& (unsigned char) raw[2] == 0xBF)
		{
			bom_offset = 3;
		}
		else if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFF && (unsigned char) raw[1] == 0xFE)
		{
			bom_offset = 2;
			utf16_be = false;
		}
		else if (raw.size () >= 2 && (unsigned char) raw[0] == 0xFE && (unsigned char) raw[1] == 0xFF)
		{
			bom_offset = 2;
			utf16_be = true;
		}

		if (bom_offset > 0)
		{
			raw.erase (0, bom_offset);
		}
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
}

File::~File ()
{
	if (handle != INVALID_HANDLE_VALUE)
	{
		CloseHandle (handle);
	}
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
}

void File::load_all ()
{
	while (!fully_loaded)
	{
		load_more ();
	}
}

bool File::save ()
{
	// The whole content is needed for the reconstruction
	load_all ();

	// The lines are kept as UTF-8 by the editor; they are joined with their
	// own newlines, so the pre-existing lines keep the newline they had
	std::string utf8;

	for (auto &l : lines)
	{
		utf8 += l.raw_data;
		utf8 += l.newline;
	}

	// The content is written in the encoding the file was opened with
	std::string content;

	if (encoding == FileEncoding::utf16)
	{
		auto wide = decode_multibyte (utf8, CP_UTF8);
		content = utf16_be ? "\xFE\xFF" : "\xFF\xFE";
		content += wide_to_utf16 (wide, utf16_be);
	}
	else if (encoding == FileEncoding::binary)
	{
		content = utf8_to_binary (utf8);
	}
	else
	{
		if (bom_offset > 0)
		{
			content += "\xEF\xBB\xBF";
		}

		content += utf8;
	}

	// The previous content is replaced with the new one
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

	if (ok)
	{
		// The file on disk now matches the loaded content
		total_size = content.size ();
	}

	return ok;
}

}