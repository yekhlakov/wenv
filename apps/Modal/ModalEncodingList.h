#pragma once

#include <string>
#include <vector>
#include "../App.h"

namespace Wenv::Apps
{

// An entry in the encoding list shown by the encoding modal
struct ModalEncodingEntry
{
	std::wstring label;
	int code_page; // -1 = binary, 65001 = UTF-8, 1200 = UTF-16 LE
};

// The encodings the modal offers, in their display order
std::vector<ModalEncodingEntry> get_modal_encoding_entries ();

// The encodings offered by the change command: no binary and no current
// encoding, so every choice actually converts the text
std::vector<ModalEncodingEntry> get_modal_change_encoding_entries (int current_code_page);

// The index of the entry matching the given file code page; the UTF-16 entries
// match both byte orders. Returns zero for an unknown code page
int find_modal_encoding_index (int code_page);

// Show the encoding selection modal of the current file editor: the list is
// drawn by ModalEncodingList, the cancel button only closes the modal
void show_encoding_modal (::Wenv::Display::Display *display, ::Wenv::Context *context);

// Show the destructive change encoding modal of the current file editor, in
// the warning color and only while the editor is in the editing mode
void show_change_encoding_modal (::Wenv::Display::Display *display, ::Wenv::Context *context);

// The encoding list shown by the encoding modal. Two modes share it: the
// default mode switches the encoding by rereading/reinterpreting the source
// bytes, the change mode transcodes the current text to the selected
// encoding (with data loss) and is destructive
class ModalEncodingList : public App
{
	// The client area of this app block, set on each draw
	::Wenv::Display::Rect own_area {};

	// The index selected by the keyboard
	int * get_selected ();

	// The first visible entry
	int * get_offset ();

	// Move the list by the given number of entries, keeping it within bounds
	void scroll_by (int delta, int count);

	// Move the selected entry by the given number of entries (clamped to the
	// list ends), keep it in view and redraw. Both the arrow keys and the
	// mouse wheel roll the selection this way
	bool move_selected (int delta);

	// Switch the current file to the given entry and close the modal
	void apply (const ModalEncodingEntry &entry);

	// Change the encoding of the current text to the given entry and close the
	// modal; the change cannot be undone
	void apply_change (const ModalEncodingEntry &entry);

	// True when the modal lists encodings for the destructive change command
	bool is_change_mode () const;

	// The encodings shown by the modal; the change mode drops binary and the
	// current encoding
	std::vector<ModalEncodingEntry> shown_entries () const;

public:
	ModalEncodingList (const std::wstring &n) : App { n } {}

	void draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area) override;
	void redraw (const std::string &path) override;
	bool handle_keydown (unsigned int key, int modifiers) override;
	bool handle_mouse_wheel (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int direction, int modifiers) override;
	bool handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) override;
};
} // namespace Wenv::Apps
