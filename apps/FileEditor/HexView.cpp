#include <Windows.h>
#include <format>
#include <string>
#include <vector>
#include "../../display/Display.h"
#include "../../display/Palette.h"
#include "../../maxy/strings.h"
#include "File.h"
#include "HexView.h"

namespace Wenv::Apps
{

// True when the wide character can be shown as itself in the text column:
// the control characters, the del and the utf-16 surrogates are shown as
// the non-printable placeholder instead
static bool is_printable (wchar_t ch)
{
	return ch >= L' ' && ch != 0x7F && (ch < 0xD800 || ch > 0xDFFF);
}

// The same check for the characters a byte maps onto directly (the binary
// bytes and the raw utf-16 code units): the c1 control range (0x80-0x9f)
// joins the non-printable ones, for the fonts render those characters
// unpredictably (as blank boxes or terminal blocks), which reads as the
// selection holes and leftovers
static bool is_raw_printable (wchar_t ch)
{
	return is_printable (ch) && !(ch >= 0x80 && ch < 0xA0);
}

// True when the byte is a utf-8 continuation byte (10xxxxxx)
static bool is_utf8_continuation (char byte)
{
	return ((unsigned char) byte & 0xC0) == 0x80;
}

// The hex dump column of one line of the table: the bytes in the lowercase
// hex, two characters each, separated by single spaces inside the groups of
// four bytes and by one more space between the groups; the places past the
// end of the file are shown as spaces, so the column keeps its width
static std::wstring hex_line_hex (const std::string &page, size_t base, int line_bytes)
{
	std::wstring hex;

	for (int i = 0; i < HexView::LINE_BYTES; i++)
	{
		if (i > 0)
		{
			hex += i % 4 == 0 ? L"  " : L" ";
		}

		if (i < line_bytes)
		{
			hex += std::format (L"{:02x}", (unsigned int) (unsigned char) page[base + i]);
		}
		else
		{
			hex += L"  ";
		}
	}

	return hex;
}

// The text column of one line of the table: the printable characters of the
// bytes interpreted in the encoding of the file (the utf-16 byte pairs, the
// utf-8 sequences or the single bytes of a code page), a dot for each
// non-printable one. The character boxes that only continue a character
// (the utf-8 continuation bytes, the second bytes of the utf-16 pairs) are
// marked in the placeholders list: they are drawn as the dark left arrows,
// so every byte keeps its own character box
static std::wstring hex_line_text (const std::string &page, size_t base, int line_bytes, int code_page, std::vector<bool> &placeholders)
{
	std::wstring text;

	for (int i = 0; i < HexView::LINE_BYTES; i++)
	{
		// The places past the end of the file: plain filler spaces
		if (i >= line_bytes)
		{
			text += L' ';
			continue;
		}

		// The utf-16 characters: the first byte of each pair holds the
		// character, the second one the placeholder (a lone trailing byte
		// at the end of the file has no character)
		if (code_page == 1200 || code_page == 1201)
		{
			if (i % 2 == 1)
			{
				text += L'\u2190';
				placeholders[i] = true;
				continue;
			}

			auto ch = L'.';

			if (i + 1 < line_bytes)
			{
				auto lo = (unsigned char) page[base + i];
				auto hi = (unsigned char) page[base + i + 1];

				ch = code_page == 1201 ? (wchar_t) ((lo << 8) | hi) : (wchar_t) ((hi << 8) | lo);
			}

			if (!is_raw_printable (ch))
			{
				ch = L'.';
			}

			if (ch == L'.')
			{
				placeholders[i] = true;
			}

			text += ch;
			continue;
		}

		// The utf-8 sequences: the character stands at its lead byte, the
		// continuation bytes following it are replaced with the placeholder
		if (code_page == 65001)
		{
			auto byte = page[base + i];

			if (is_utf8_continuation (byte))
			{
				text += L'\u2190';
				placeholders[i] = true;
				continue;
			}

			auto ch = L'.';

			// A sequence may run past the end of the line, so the bytes of
			// the following lines of the page back it up; an incomplete
			// sequence at the very end of the file has no character
			auto avail = (int) page.size () - (int) (base + i);
			auto length = min (utf8_char_length (byte), avail);

			if (length > 0)
			{
				auto wide = maxy::strings::utf8towchar (page.substr (base + i, (size_t) length));

				if (!wide.empty ())
				{
					ch = wide[0];
				}
			}

			if (!is_raw_printable (ch))
			{
				ch = L'.';
			}

			if (ch == L'.')
			{
				placeholders[i] = true;
			}

			text += ch;
			continue;
		}

		// The single-byte encodings: every byte is one character, decoded in
		// the code page of the file (the binary one maps the bytes as they
		// are); a byte the code page cannot decode alone (the lead byte of
		// a double-byte pair) shows the placeholder
		auto ch = L'.';
		auto raw = false;

		if (code_page < 0)
		{
			// The binary content: the byte maps onto its own codepoint, the
			// c1 controls among them
			ch = (wchar_t) (unsigned char) page[base + i];
			raw = true;
		}
		else
		{
			wchar_t wide = 0;

			if (MultiByteToWideChar ((UINT) code_page, 0, &page[base + i], 1, &wide, 1) > 0)
			{
				ch = wide;
			}
		}

		if (!(raw ? is_raw_printable (ch) : is_printable (ch)))
		{
			ch = L'.';
		}

		if (ch == L'.')
		{
			placeholders[i] = true;
		}

		text += ch;
	}

	return text;
}

void HexView::ensure (const std::wstring &new_path)
{
	// The right file is already open
	if (handle != INVALID_HANDLE_VALUE && path == new_path)
	{
		return;
	}

	close ();

	handle = CreateFileW (
		new_path.c_str (),
		GENERIC_READ,
		FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr,
		OPEN_EXISTING,
		FILE_ATTRIBUTE_NORMAL,
		nullptr
	);

	// A file that cannot be opened (a new one that is not saved yet) shows
	// an empty table
	if (handle == INVALID_HANDLE_VALUE)
	{
		return;
	}

	LARGE_INTEGER file_size;

	if (!GetFileSizeEx (handle, &file_size))
	{
		close ();
		return;
	}

	path = new_path;
	size = (std::uint64_t) file_size.QuadPart;
}

std::uint64_t HexView::byte_size () const
{
	return buffer_source != nullptr ? buffer_source->raw_buffer ().size () : size;
}

void HexView::close ()
{
	if (handle != INVALID_HANDLE_VALUE)
	{
		CloseHandle (handle);
	}

	handle = INVALID_HANDLE_VALUE;
	path.clear ();
	size = 0;
	buffer_source = nullptr;
}

int HexView::address_width () const
{
	// The offset of the last hex line of the file (an empty file has none)
	auto total = byte_size ();
	auto last = total == 0 ? 0 : (total - 1) / LINE_BYTES * LINE_BYTES;

	auto width = 1;

	for (auto v = last; v > 0xF; v >>= 4)
	{
		width++;
	}

	return width;
}

std::string HexView::read_bytes (int line, int count)
{
	// The bytes of the given run of the hex lines of the file
	auto from = (std::uint64_t) max (line, 0) * LINE_BYTES;

	return read_range (from, from + (std::uint64_t) max (count, 0) * LINE_BYTES);
}

std::string HexView::read_range (std::uint64_t from, std::uint64_t to)
{
	// The edited content comes from the in-memory buffer with no disk reads
	if (buffer_source != nullptr)
	{
		auto &raw = buffer_source->raw_buffer ();
		auto total = (std::uint64_t) raw.size ();

		if (from >= total)
		{
			return {};
		}

		to = min (to, total);

		if (to <= from)
		{
			return {};
		}

		return raw.substr ((size_t) from, (size_t) (to - from));
	}

	std::string bytes;

	if (handle == INVALID_HANDLE_VALUE || from >= size)
	{
		return bytes;
	}

	// The range is clamped to the file: a range that reaches past its end
	// returns the rest of it
	to = min (to, size);

	if (to <= from)
	{
		return bytes;
	}

	auto want = to - from;

	LARGE_INTEGER position;
	position.QuadPart = (LONGLONG) from;

	if (!SetFilePointerEx (handle, position, nullptr, FILE_BEGIN))
	{
		return bytes;
	}

	bytes.resize ((size_t) want);

	DWORD got = 0;

	if (!ReadFile (handle, bytes.data (), (DWORD) want, &got, nullptr))
	{
		bytes.clear ();
		return bytes;
	}

	bytes.resize (got);

	return bytes;
}

bool HexView::resolve_selection (std::int64_t offset, bool text_domain, int code_page, std::uint64_t &from, std::uint64_t &to)
{
	auto total = byte_size ();

	// A file without bytes has nothing to select
	if (total == 0)
	{
		return false;
	}

	// The offset is kept within the file: the drags and the presses past
	// its end select its last character
	auto place = (std::uint64_t) max ((std::int64_t) 0, min (offset, (std::int64_t) total - 1));

	// The hex domain selects whole bytes
	from = place;
	to = min (place + 1, total);

	if (!text_domain)
	{
		return true;
	}

	// The text domain selects whole characters
	if (code_page == 1200 || code_page == 1201)
	{
		// Every utf-16 character takes the byte pair it starts at: an odd
		// byte is the second half of the pair before it
		from = place - place % 2;
		to = min (from + 2, total);

		return true;
	}

	if (code_page == 65001)
	{
		// A continuation byte belongs to the character its lead byte starts
		// somewhere to the left; at most three of them may follow the lead
		auto lead = place;

		while (place - lead < 3 && lead > 0)
		{
			auto previous = read_range (lead - 1, lead);

			if (previous.empty () || !is_utf8_continuation (previous[0]))
			{
				break;
			}

			lead--;
		}

		from = lead;

		// The character spans the bytes its lead byte announces; a
		// character cut by the end of the file spans the rest of it
		auto head = read_range (lead, lead + 1);
		auto length = head.empty () ? 1 : utf8_char_length (head[0]);

		to = min (lead + length, total);

		return true;
	}

	// The single-byte encodings: every byte is a character of its own
	return true;
}

void HexView::begin_selection (bool text_domain, std::int64_t offset, int code_page)
{
	std::uint64_t from = 0;
	std::uint64_t to = 0;

	if (!resolve_selection (offset, text_domain, code_page, from, to))
	{
		return;
	}

	selection_present = true;
	selection_text_domain = text_domain;
	mouse_selecting = true;

	// The pressed byte is the anchor of the drag: alone it is the whole
	// selection so far
	drag_anchor_from = from;
	drag_anchor_to = to;
	selection_from = from;
	selection_to = to;
}

void HexView::drag_selection (std::int64_t offset, int code_page)
{
	std::uint64_t from = 0;
	std::uint64_t to = 0;

	if (!mouse_selecting || !resolve_selection (offset, selection_text_domain, code_page, from, to))
	{
		return;
	}

	// The selection spans from the far end of the anchor to the near end of
	// the character the mouse is over
	selection_from = min (drag_anchor_from, from);
	selection_to = max (drag_anchor_to, to);
}

std::string HexView::selection_text (int code_page)
{
	if (!selection_present)
	{
		return {};
	}

	auto bytes = read_range (selection_from, selection_to);

	if (bytes.empty ())
	{
		return {};
	}

	// The hex domain copies the hex digits of the bytes, without the spaces
	// they are drawn with
	if (!selection_text_domain)
	{
		std::string hex;

		for (auto b : bytes)
		{
			hex += std::format ("{:02x}", (unsigned int) (unsigned char) b);
		}

		return hex;
	}

	// The text domain copies the characters the bytes decode to; the
	// newlines of the file itself are copied like any other character
	if (code_page == 65001)
	{
		return bytes;
	}

	if (code_page == 1200 || code_page == 1201)
	{
		return maxy::strings::wchartoutf8 (utf16_to_wide (bytes, code_page == 1201));
	}

	if (code_page < 0)
	{
		return binary_to_utf8 (bytes);
	}

	auto wide = decode_multibyte (bytes, (UINT) code_page);

	// A code page that cannot decode the bytes keeps them as characters
	return wide.empty () ? binary_to_utf8 (bytes) : maxy::strings::wchartoutf8 (wide);
}

void HexView::draw (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, int top, File *file)
{
	if (area.width <= 0 || area.height <= 0)
	{
		return;
	}

	auto width = address_width ();

	// The encoding the text column interprets the bytes in
	auto code_page = file != nullptr ? file->get_code_page () : 65001;

	// One line is read past the visible ones, so the utf-8 character
	// starting at the end of the last visible line can still be decoded
	auto page = read_bytes (top, area.height + 1);

	// The places the table columns start at
	auto hex_x = hex_column_x (area.x);
	auto text_x = text_column_x (area.x);

	for (int row = 0; row < area.height; row++)
	{
		auto line = top + row;

		// The place of the line within the page: the page starts at the top
		// line, so the rows are offset by their own number, not by the
		// number of the file line they show
		auto base = (size_t) row * LINE_BYTES;

		::Wenv::Display::Rect r { area.x, area.y + row, area.width, 1 };

		// The rows past the end of the file are left empty
		if (base >= page.size ())
		{
			display.with_color (::Wenv::Display::Palette::Default_color);
			display.print_line (r, L"", display.PF_ERASE_BACKGROUND);
			continue;
		}

		auto line_bytes = min (LINE_BYTES, (int) (page.size () - base));

		// The part of the string at the given place that fits into the
		// client area: the table may be wider than the area is
		auto clipped = [area] (std::wstring s, int x)
		{
			auto avail = area.width - (x - area.x);

			if (avail <= 0)
			{
				return std::wstring {};
			}

			return s.substr (0, min ((size_t) avail, s.size ()));
		};

		// The row is erased first, so the gaps between the columns hold
		// nothing but the empty background
		display.with_color (::Wenv::Display::Palette::Default_color);
		display.print_line (r, L"", display.PF_ERASE_BACKGROUND);

		// The byte offset of the line, in the dark color
		display.with_color (::Wenv::Display::Palette::Dark_element_color);
		display.print_line (area.x, r.y, clipped (std::format (L"{:0{}x}", (std::uint64_t) line * LINE_BYTES, width), area.x));

		// The hex dump of the bytes
		display.with_color (::Wenv::Display::Palette::Default_color);
		display.print_line (hex_x, r.y, clipped (hex_line_hex (page, base, line_bytes), hex_x));

		// The printable characters of the bytes; the placeholder boxes are
		// drawn over in the dark color
		std::vector<bool> placeholders (LINE_BYTES, false);
		auto text = hex_line_text (page, base, line_bytes, code_page, placeholders);

		display.print_line (text_x, r.y, clipped (text, text_x));

		display.with_color (::Wenv::Display::Palette::Dark_element_color);

		for (int i = 0; i < LINE_BYTES; i++)
		{
			if (placeholders[i] && text_x + i < area.x + area.width)
			{
				display.print_char (text_x + i, r.y, text[i]);
			}
		}

		display.with_color (::Wenv::Display::Palette::Default_color);

		// The part of the mouse selection falling on this row is drawn over
		// with the selected color variants
		draw_selection_band (display, area, page, base, (std::uint64_t) line * LINE_BYTES, line_bytes, hex_x, text_x, r.y, code_page);
	}
}

void HexView::draw_selection_band (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, const std::string &page, size_t base, std::uint64_t line_start, int line_bytes, int hex_x, int text_x, int row_y, int code_page)
{
	if (!selection_present || line_bytes <= 0)
	{
		return;
	}

	// The part of the selection covering this line of the table
	auto from = max (selection_from, line_start);
	auto to = min (selection_to, line_start + line_bytes);

	if (to <= from)
	{
		return;
	}

	if (!selection_text_domain)
	{
		// The hex digits of the selected bytes, each pair drawn again in
		// the selected variant of the default color
		display.with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_selected);

		for (auto offset = from; offset < to; offset++)
		{
			auto i = (int) (offset - line_start);
			auto x = hex_x + hex_byte_column (i);

			// A pair that does not fit into the area whole is left alone
			if (x + 2 <= area.x + area.width)
			{
				display.print_line (x, row_y, std::format (L"{:02x}", (unsigned int) (unsigned char) page[base + i]));
			}
		}

		display.with_color (::Wenv::Display::Palette::Default_color);
		return;
	}

	// The character boxes of the selected bytes: every box of the range,
	// the placeholder ones (the non-printable dots and the left arrows)
	// included, is drawn again in the selected variant of the default
	// color, so the selected characters read as one solid band
	std::vector<bool> placeholders (LINE_BYTES, false);
	auto text = hex_line_text (page, base, line_bytes, code_page, placeholders);

	display.with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_selected);

	for (auto offset = from; offset < to; offset++)
	{
		auto i = (int) (offset - line_start);

		if (text_x + i < area.x + area.width)
		{
			display.print_char (text_x + i, row_y, text[i]);
		}
	}

	display.with_color (::Wenv::Display::Palette::Default_color);
}

}
