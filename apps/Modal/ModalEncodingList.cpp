#include <algorithm>
#include <string>
#include <vector>
#include <Windows.h>
#include "../../display/Display.h"
#include "../../display/Palette.h"
#include "../../display/Modal.h"
#include "../../Context.h"
#include "../FileEditor/File.h"
#include "../FileEditor/FileEditor.h"
#include "../App.h"
#include "ModalEncodingList.h"

namespace Wenv::Apps
{

// The visible height of the encoding list; the modal is sized to fit it and
// the list scrolls when the entries do not
static constexpr int ENCODING_LIST_HEIGHT = 16;

std::vector<ModalEncodingEntry> get_modal_encoding_entries ()
{
	return
	{
		{ L"Binary", -1 },
		{ L"Utf-8", 65001 },
		{ L"Ucs-16", 1200 },

		{ L"Windows-1250 Central European", 1250 },
		{ L"Windows-1251 Cyrillic", 1251 },
		{ L"Windows-1252 Western European", 1252 },
		{ L"Windows-1253 Greek", 1253 },
		{ L"Windows-1254 Turkish", 1254 },
		{ L"Windows-1255 Hebrew", 1255 },
		{ L"Windows-1256 Arabic", 1256 },
		{ L"Windows-1257 Baltic", 1257 },
		{ L"Windows-1258 Vietnamese", 1258 },

		{ L"866 oem cyrillic", 866 },
		{ L"20866 koi8-r", 20866 },

		{ L"iso-8859-1 Western European", 28591 },
		{ L"iso-8859-2 Central European", 28592 },
		{ L"iso-8859-3 South European", 28593 },
		{ L"iso-8859-4 North European", 28594 },
		{ L"iso-8859-5 Cyrillic", 28595 },
		{ L"iso-8859-6 Arabic", 28596 },
		{ L"iso-8859-7 Greek", 28597 },
		{ L"iso-8859-8 Hebrew", 28598 },
		{ L"iso-8859-9 Turkish", 28599 },
		{ L"iso-8859-13 Baltic", 28603 },
		{ L"iso-8859-15 Western European", 28605 }
	};
}

// The UTF-16 list entry matches both byte orders of the current file
static bool is_current_entry (const ModalEncodingEntry &entry, int code_page)
{
	if (entry.code_page == 1200)
	{
		return code_page == 1200 || code_page == 1201;
	}

	return entry.code_page == code_page;
}

std::vector<ModalEncodingEntry> get_modal_change_encoding_entries (int current_code_page)
{
	auto entries = get_modal_encoding_entries ();
	std::vector<ModalEncodingEntry> result;

	// A change must actually change something: binary has no text form and
	// the current encoding is already in effect
	for (auto &entry : entries)
	{
		if (entry.code_page != -1 && !is_current_entry (entry, current_code_page))
		{
			result.push_back (entry);
		}
	}

	return result;
}

int find_modal_encoding_index (int code_page)
{
	auto entries = get_modal_encoding_entries ();

	for (int i = 0; i < (int) entries.size (); i++)
	{
		if (is_current_entry (entries[(size_t) i], code_page))
		{
			return i;
		}
	}

	return 0;
}

// The code page of the current file; UTF-8 when there is no file
static int current_file_code_page (::Wenv::Display::Display *display)
{
	auto ctx = display != nullptr ? display->get_context ("file-editor") : nullptr;
	File *file = ctx != nullptr ? ctx->get<File> ("file") : nullptr;

	return file != nullptr ? file->get_code_page () : 65001;
}

// Show one of the two encoding list modals. The change one is drawn in the
// warning color and lists neither binary nor the current encoding
static void show_encoding_list_modal
(
	::Wenv::Display::Display *display,
	::Wenv::Context *context,
	bool change_mode
)
{
	if (display == nullptr || context == nullptr)
	{
		return;
	}

	auto current = current_file_code_page (display);
	auto entries = change_mode
		? get_modal_change_encoding_entries (current)
		: get_modal_encoding_entries ();

	if (entries.empty ())
	{
		return;
	}

	auto selected_index = change_mode ? 0 : find_modal_encoding_index (current);

	auto modal_context = display->get_context ("modal");

	if (modal_context != nullptr)
	{
		// The list starts with the selected entry in view; the change modal
		// announces its mode to the list app through the shared context
		modal_context->set ("modal-encoding-selected", new int { selected_index });
		modal_context->set
		(
			"modal-encoding-offset",
			new int { change_mode ? 0 : max (0, selected_index - ENCODING_LIST_HEIGHT / 2) }
		);
		modal_context->set ("modal-encoding-change", new bool { change_mode });
	}

	// The modal text is not drawn by the list app, but the modal measures it
	// to size the list block. The text is made of the same number of equal
	// single-word lines: the wrapping routine then reports the wanted width
	// and the visible entry count without reflowing the labels
	auto longest = 0;

	for (auto &entry : entries)
	{
		longest = max (longest, (int) entry.label.size ());
	}

	auto placeholder_width = (size_t) longest + 3;
	std::wstring placeholder;

	for (int i = 0; i < ENCODING_LIST_HEIGHT; i++)
	{
		if (i > 0)
		{
			placeholder += L'\n';
		}

		placeholder += std::wstring (placeholder_width, L'X');
	}

	std::vector<::Wenv::Display::ModalButton> buttons
	{
		{ L"cancel", nullptr }
	};

	auto border_color = change_mode
		? ::Wenv::Display::Palette::Warning_element_color
		: ::Wenv::Display::Palette::Active_element_color;
	auto text_color = change_mode
		? ::Wenv::Display::Palette::Warning_element_color
		: ::Wenv::Display::Palette::Default_color;

	// The list owns the keyboard focus, so no button is active initially. The
	// call is split into lines because it carries the modal's color scheme
	display->show_modal
	(
		change_mode ? "change-encoding" : "encoding",
		change_mode ? L"Change encoding" : L"Encoding",
		placeholder,
		buttons,
		border_color,
		text_color,
		text_color,
		L"",
		-1
	);
}

void show_encoding_modal (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	show_encoding_list_modal (display, context, false);
}

void show_change_encoding_modal (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	// The change is an edit operation, so viewing a file does not offer it
	if (context == nullptr || !*context->get<bool> ("is_editing", [] () { return new bool { false }; }))
	{
		return;
	}

	show_encoding_list_modal (display, context, true);
}

bool ModalEncodingList::is_change_mode () const
{
	if (current_context == nullptr)
	{
		return false;
	}

	auto flag = current_context->get<bool> ("modal-encoding-change");

	return flag != nullptr && *flag;
}

std::vector<ModalEncodingEntry> ModalEncodingList::shown_entries () const
{
	return is_change_mode ()
		? get_modal_change_encoding_entries (current_file_code_page (current_display))
		: get_modal_encoding_entries ();
}

int * ModalEncodingList::get_selected ()
{
	auto selected = current_context->get<int> ("modal-encoding-selected");

	if (selected == nullptr)
	{
		auto current = is_change_mode ()
			? 0
			: find_modal_encoding_index (current_file_code_page (current_display));
		selected = current_context->set ("modal-encoding-selected", new int { current });
	}

	return selected;
}

int * ModalEncodingList::get_offset ()
{
	auto offset = current_context->get<int> ("modal-encoding-offset");

	if (offset == nullptr)
	{
		offset = current_context->set ("modal-encoding-offset", new int { 0 });
	}

	return offset;
}

void ModalEncodingList::draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area)
{
	App::draw (display, path, client_area);

	own_area = client_area;

	redraw (path);
}

void ModalEncodingList::redraw (const std::string &path)
{
	(void) path;

	if (current_display == nullptr || current_context == nullptr || own_area.width < 1 || own_area.height < 1)
	{
		return;
	}

	auto entries = shown_entries ();

	if (entries.empty ())
	{
		return;
	}

	// In the change mode the whole list is drawn in the warning color: the
	// operation loses characters that the selected encoding cannot represent
	auto base_color = is_change_mode ()
		? ::Wenv::Display::Palette::Warning_element_color
		: ::Wenv::Display::Palette::Default_color;

	auto selected = get_selected ();
	auto offset = get_offset ();
	auto count = (int) entries.size ();
	auto visible = own_area.height;

	*selected = std::clamp (*selected, 0, count - 1);
	*offset = std::clamp (*offset, 0, max (0, count - visible));

	auto current = current_file_code_page (current_display);

	// The scrollbar takes the rightmost column when the list does not fit
	auto has_scrollbar = count > visible && own_area.height >= 3;
	auto text_width = own_area.width - (has_scrollbar ? 1 : 0);

	current_display->with_color (base_color, true);
	current_display->print_line (own_area, L"", current_display->PF_ERASE_BACKGROUND);

	for (int row = 0; row < visible; row++)
	{
		auto index = *offset + row;

		if (index >= count)
		{
			break;
		}

		auto &entry = entries[(size_t) index];
		auto is_selected = index == *selected;
		auto is_current = is_current_entry (entry, current);

		auto line = std::wstring { is_current ? L"\u25CF " : L"  " };
		line += entry.label;

		if ((int) line.size () > text_width)
		{
			line.resize ((size_t) text_width);
		}

		current_display->with_color
		(
			is_current
				? ::Wenv::Display::Palette::Warning_element_color
				: base_color,
			is_selected
				? ::Wenv::Display::Palette::Variant_selected
				: ::Wenv::Display::Palette::Variant_regular
		);

		::Wenv::Display::Rect row_area { own_area.x, own_area.y + row, text_width, 1 };
		current_display->print_line (row_area, line, current_display->PF_ERASE_BACKGROUND | current_display->PF_LEFT);
	}

	// The scrollbar: arrows on the ends, the dimmed track and the thumb
	if (has_scrollbar)
	{
		auto bar_x = own_area.x + own_area.width - 1;

		current_display->with_color (::Wenv::Display::Palette::Active_element_color, ::Wenv::Display::Palette::Variant_highlight);
		current_display->print_char ((size_t) bar_x, (size_t) own_area.y, L'\u25B2');
		current_display->print_char ((size_t) bar_x, (size_t) (own_area.y + own_area.height - 1), L'\u25BC');

		auto track_top = own_area.y + 1;
		auto track_height = own_area.height - 2;
		auto max_offset = max (0, count - visible);
		auto thumb_height = max (1, track_height * visible / count);
		auto thumb_top = track_height > thumb_height && max_offset > 0
			? (*offset * (track_height - thumb_height)) / max_offset
			: 0;

		for (int i = 0; i < track_height; i++)
		{
			auto is_thumb = i >= thumb_top && i < thumb_top + thumb_height;

			current_display->with_color
			(
				is_thumb
					? ::Wenv::Display::Palette::Active_element_color
					: ::Wenv::Display::Palette::Dark_element_color,
				::Wenv::Display::Palette::Variant_regular
			);

			current_display->print_char ((size_t) bar_x, (size_t) (track_top + i), is_thumb ? L'\u2593' : L'\u2591');
		}
	}

	// Restore the default colors so they do not leak outside the list
	current_display->with_color (::Wenv::Display::Palette::Default_color);
}

void ModalEncodingList::scroll_by (int delta, int count)
{
	auto visible = max (1, own_area.height);
	auto offset = get_offset ();

	*offset = std::clamp (*offset + delta, 0, max (0, count - visible));

	redraw ("");
}

void ModalEncodingList::apply (const ModalEncodingEntry &entry)
{
	if (current_display == nullptr)
	{
		return;
	}

	// The change list applies a destructive conversion instead of a harmless
	// reinterpretation of the source bytes
	if (is_change_mode ())
	{
		apply_change (entry);
		return;
	}

	auto display = current_display;

	// The modal is gone before the file content is reinterpreted and redrawn
	display->close_modal ();
	editor_switch_encoding (display, entry.code_page);
}

void ModalEncodingList::apply_change (const ModalEncodingEntry &entry)
{
	if (current_display == nullptr)
	{
		return;
	}

	auto display = current_display;

	// The modal is gone before the text is converted and redrawn
	display->close_modal ();
	editor_change_encoding (display, entry.code_page);
}

// Move the selected entry by the given number of entries (clamped to the
// list ends), keep the selection in view and redraw
bool ModalEncodingList::move_selected (int delta)
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	auto entries = shown_entries ();
	auto count = (int) entries.size ();

	if (count < 1)
	{
		return false;
	}

	auto selected = get_selected ();
	auto offset = get_offset ();
	auto visible = max (1, own_area.height);

	*selected = std::clamp (*selected + delta, 0, count - 1);

	// The selection is always kept in view
	if (*selected < *offset)
	{
		*offset = *selected;
	}

	if (*selected >= *offset + visible)
	{
		*offset = *selected - visible + 1;
	}

	*offset = std::clamp (*offset, 0, max (0, count - visible));

	redraw ("");
	return true;
}

bool ModalEncodingList::handle_keydown (unsigned int key, int modifiers)
{
	(void) modifiers;

	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	auto entries = shown_entries ();

	if (entries.empty ())
	{
		return false;
	}

	if (key == VK_ESCAPE)
	{
		current_display->close_modal ();
		return true;
	}

	// The movement keys roll the selection the way the mouse wheel does
	auto visible = max (1, own_area.height);

	if (key == VK_UP)
	{
		return move_selected (-1);
	}

	if (key == VK_DOWN)
	{
		return move_selected (1);
	}

	if (key == VK_PRIOR)
	{
		return move_selected (-visible);
	}

	if (key == VK_NEXT)
	{
		return move_selected (visible);
	}

	if (key == VK_HOME)
	{
		return move_selected (-(int) entries.size ());
	}

	if (key == VK_END)
	{
		return move_selected ((int) entries.size ());
	}

	if (key == VK_RETURN)
	{
		apply (entries[(size_t) *get_selected ()]);
		return true;
	}

	return false;
}

bool ModalEncodingList::handle_mouse_wheel (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int direction, int modifiers)
{
	(void) client_area;
	(void) position;
	(void) modifiers;

	// The wheel rolls the selection the way the arrow keys move it
	return move_selected (direction);
}

bool ModalEncodingList::handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers)
{
	// Only the plain left-button clicks choose the encoding
	if (modifiers & (MOUSE_RIGHT_BUTTON | MOUSE_DOUBLE_CLICK))
	{
		return false;
	}

	if (current_display == nullptr || current_context == nullptr || client_area.width < 1 || client_area.height < 1)
	{
		return false;
	}

	auto entries = shown_entries ();

	if (entries.empty ())
	{
		return false;
	}

	auto offset = get_offset ();
	auto selected = get_selected ();
	auto count = (int) entries.size ();
	auto has_scrollbar = count > client_area.height && client_area.height >= 3;

	// The arrows on the ends of the scrollbar scroll the list one entry at a
	// time and never change the selected encoding
	if (has_scrollbar && position.x == client_area.width - 1)
	{
		if (position.y == 0)
		{
			scroll_by (-1, count);
			return true;
		}

		if (position.y == client_area.height - 1)
		{
			scroll_by (1, count);
			return true;
		}

		return false;
	}

	auto index = *offset + position.y;

	if (index < 0 || index >= count)
	{
		return false;
	}

	*selected = index;
	apply (entries[(size_t) index]);

	return true;
}

} // namespace Wenv::Apps
