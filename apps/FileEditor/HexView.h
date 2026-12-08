#pragma once

#include <Windows.h>
#include <cstdint>
#include <string>
#include "../../Types.h"

namespace Wenv::Apps
{

class File;

// The hex view of the file viewer/editor: a table of fixed-size byte lines
// with the address, the hex dump and the text columns. The bytes are read
// from the file on disk in the viewing mode and from the in-memory buffer of
// the file in the editing one, so the table always shows the raw byte
// representation of the content however the text mode interprets it
class HexView
{
	// The file the handle is opened for; empty while the handle is closed
	std::wstring path;

	HANDLE handle = INVALID_HANDLE_VALUE;

	// The size of the opened file; the addresses and the line count are
	// counted against it
	std::uint64_t size = 0;

	// The file whose in-memory byte buffer supplies the bytes while the hex
	// editing is on; null while the bytes are read from the disk handle
	File *buffer_source = nullptr;

	// The number of bytes the table shows: the edited buffer when it is
	// present, the size of the disk file otherwise
	std::uint64_t byte_size () const;

	// The selection made with the mouse in one of the columns: the domain
	// (the text or the hex one) and the byte range it covers. The text
	// domain selections cover whole characters, the hex one whole bytes
	bool selection_present = false;
	bool selection_text_domain = false;
	std::uint64_t selection_from = 0;
	std::uint64_t selection_to = 0;

	// True while the mouse drag selection is in progress; the anchor is the
	// character (the byte) the drag has started on, the other end follows
	// the mouse
	bool mouse_selecting = false;
	std::uint64_t drag_anchor_from = 0;
	std::uint64_t drag_anchor_to = 0;

public:

	// The bytes of one hex line of the table
	static constexpr int LINE_BYTES = 16;

	// The width of the hex dump column: two characters per byte, one space
	// between the bytes and one more between the groups of four
	static constexpr int HEX_WIDTH = LINE_BYTES * 2 + (LINE_BYTES - 1) + (LINE_BYTES / 4 - 1);

	// The gap between the table columns, in characters
	static constexpr int COLUMN_GAP = 2;

	HexView () = default;

	~HexView () { close (); }

	HexView (const HexView &) = delete;
	HexView &operator= (const HexView &) = delete;

	// Close the handle and forget the file
	void close ();

	// Use the raw buffer of the given file as the source of the bytes, or
	// return to reading the file from disk when the argument is null
	void set_buffer_source (File *file) { buffer_source = file; }

	// Make sure the handle is open for the given file: the handle is
	// reopened whenever the path differs from the remembered one
	void ensure (const std::wstring &new_path);

	// The number of the hex lines of the file: the whole lines plus the
	// partial one at the end, if any
	int line_count () const { return (int) ((byte_size () + LINE_BYTES - 1) / LINE_BYTES); }

	// The width of the address column: the number of characters the byte
	// offset of the last line takes, at least one
	int address_width () const;

	// The first column of the given byte in the hex dump row
	static int hex_byte_column (int byte) { return byte * 3 + byte / 4; }

	// The byte (0..LINE_BYTES-1) the given column of the hex dump row shows;
	// the separator spaces belong to the byte to the left of them
	static int hex_byte_at (int column)
	{
		for (auto i = LINE_BYTES - 1; i > 0; i--)
		{
			if (column >= hex_byte_column (i))
			{
				return i;
			}
		}

		return 0;
	}

	// The columns the hex dump and the text ones start at within a client
	// area of the given left edge
	int hex_column_x (int area_x) const { return area_x + address_width () + COLUMN_GAP; }
	int text_column_x (int area_x) const { return hex_column_x (area_x) + HEX_WIDTH + COLUMN_GAP; }

	// The state of the mouse selection (see the fields above)
	bool has_selection () const { return selection_present; }
	bool is_selecting () const { return mouse_selecting; }
	bool is_text_domain () const { return selection_text_domain; }

	// Forget the selection and stop the drag, if one is in progress
	void clear_selection ()
	{
		selection_present = false;
		selection_text_domain = false;
		selection_from = 0;
		selection_to = 0;
		mouse_selecting = false;
		drag_anchor_from = 0;
		drag_anchor_to = 0;
	}

	// Begin the mouse drag selection at the given byte offset of the file:
	// the byte (the character it belongs to in the text domain) becomes the
	// whole selection until the drag extends it
	void begin_selection (bool text_domain, std::int64_t offset, int code_page);

	// Extend the mouse drag selection to the given byte offset of the file
	void drag_selection (std::int64_t offset, int code_page);

	// The mouse button has been released: the drag is over, the selection
	// stays in place
	void end_mouse_drag () { mouse_selecting = false; }

	// The selected bytes as text: the contiguous lowercase hex digits of
	// the bytes in the hex domain, the characters they decode to in the
	// given encoding in the text one
	std::string selection_text (int code_page);

	// The bytes of the given range of the file, less at the end of it
	std::string read_range (std::uint64_t from, std::uint64_t to);

	// Draw the visible portion of the table: the rows from the given top
	// line within the given area. The file tells the encoding the text
	// column interprets the bytes in
	void draw (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, int top, File *file);

private:

	// The bytes of the given run of hex lines of the file, less at the end
	// of it; empty past the end or when the file cannot be read
	std::string read_bytes (int line, int count);

	// The byte range of the character (the text domain) or the single byte
	// (the hex one) at the given offset, clamped into the file bounds;
	// false when the file has no bytes
	bool resolve_selection (std::int64_t offset, bool text_domain, int code_page, std::uint64_t &from, std::uint64_t &to);

	// Overdraw the part of the selection falling on the given row of the
	// table with the selected color variants
	void draw_selection_band (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, const std::string &page, size_t base, std::uint64_t line_start, int line_bytes, int hex_x, int text_x, int row_y, int code_page);
};

}
