#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <Windows.h>
#include "../../display/Display.h"
#include "../../display/Modal.h"
#include "../../display/Palette.h"
#include "../../layout/Grid.h"
#include "../../Context.h"
#include "FileList.h"
#include "QuickSearch.h"

namespace Wenv::Apps
{

// The width of the "Search: " label in front of the input box
static constexpr int QUICK_SEARCH_LABEL_WIDTH = 8;

// The width of the "[x] A=a" checkbox
static constexpr int QUICK_SEARCH_CHECKBOX_WIDTH = 7;

// The maximum width of the result counter at the right end of the popup
static constexpr int QUICK_SEARCH_RESULT_WIDTH = 10;

// The positions of the quicksearch popup parts within its one-line client area
struct QuickSearch_layout
{
	int input_x = QUICK_SEARCH_LABEL_WIDTH;
	int input_width = 0;
	int checkbox_x = 0;
	int checkbox_width = QUICK_SEARCH_CHECKBOX_WIDTH;
	int result_x = 0;
	int result_width = 0;
};

// Lay the search label, the input box, the checkbox and the result area out
// from left to right; the input box takes the remaining width
static QuickSearch_layout make_quick_search_layout (int width)
{
	QuickSearch_layout layout;

	if (width < QUICK_SEARCH_LABEL_WIDTH + 12)
	{
		// Too narrow for the checkbox and the result area: only the input box
		layout.checkbox_width = 0;
		layout.input_width = (std::max) (0, width - layout.input_x);
		return layout;
	}

	layout.result_width = width > 22 ? (std::min) (QUICK_SEARCH_RESULT_WIDTH, width - 22) : 0;
	layout.result_x = width - layout.result_width;
	layout.checkbox_x = layout.result_x - (layout.result_width > 0 ? 1 : 0) - layout.checkbox_width;
	layout.input_width = layout.checkbox_x - 1 - layout.input_x;

	return layout;
}

// Print the given text at the offset inside the client area, clipping it to
// the client area right edge
static void print_quick_search_text (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, int dx, int dy, const std::wstring &text)
{
	if (dx < 0 || dx >= area.width || dy < 0 || dy >= area.height || text.empty ())
	{
		return;
	}

	auto len = (std::min) ((int) text.size (), area.width - dx);
	display.print_line (area.x + dx, area.y + dy, text.substr (0, (size_t) len));
}

// Convert the keypress into character(s) honoring the shift state and insert
// them into the text just before the cursor; the cursor moves past the
// inserted characters. Keys with ctrl or alt held are shortcuts, not text
static bool insert_typed_chars (unsigned int key, int modifiers, std::wstring &text, int &cursor)
{
	constexpr int ctrl = 1;
	constexpr int alt = 4;

	if ((modifiers & ctrl) || (modifiers & alt))
	{
		return false;
	}

	// The key to character conversion uses the shift state of the modifiers
	BYTE keys[256] = {};
	if (modifiers & 2)
	{
		keys[VK_SHIFT] = 0x80;
	}

	wchar_t chars[8] = {};
	auto converted = ToUnicode (key, 0, keys, chars, (int) std::size (chars), 0);

	if (converted <= 0)
	{
		return false;
	}

	// Control characters (e.g. the tab) are keys of their own, not text input
	for (int i = 0; i < converted; i++)
	{
		if (chars[i] < L' ')
		{
			return false;
		}
	}

	text.insert (cursor, chars, (size_t) converted);
	cursor += converted;

	return true;
}

// Whether the key is a bare modifier key (the popup consumes it without
// closing or changing anything)
static bool is_modifier_key (unsigned int key)
{
	switch (key)
	{
	case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
	case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
	case VK_MENU: case VK_LMENU: case VK_RMENU:
		return true;
	default:
		return false;
	}
}

void toggle_quick_search (::Wenv::Display::Display *display, ::Wenv::Context *panel)
{
	if (display == nullptr || panel == nullptr)
	{
		return;
	}

	auto modal = display->get_modal ("quicksearch");

	if (modal == nullptr)
	{
		return;
	}

	// A repeated Ctrl+F or Alt+S hides the popup
	if (display->current_modal == modal)
	{
		display->close_modal ();
		return;
	}

	// Another modal is showing; it owns the keyboard
	if (display->current_modal != nullptr)
	{
		return;
	}

	auto display_height = (int) display->data.size ();
	auto display_width = display_height > 0 ? (int) display->data[0].size () : 0;

	if (display_width < 2 || display_height < 3)
	{
		return;
	}

	// The popup covers the whole width of the panel it was opened for: look
	// the panel block rectangle up in the baked root grid, falling back to
	// half of the display when the grid is unavailable
	::Wenv::Display::Rect panel_rect { 0, 0, display_width / 2, display_height };
	auto panel_found = false;

	if (display->grid != nullptr)
	{
		for (size_t i = 0; i < display->grid->blocks.size (); i++)
		{
			auto &block = display->grid->blocks[i];

			if (block.context != panel)
			{
				continue;
			}

			auto path = std::format ("root.{}", i);
			auto instance = block.instances.find (path);

			if (instance != block.instances.end ())
			{
				panel_rect = instance->second.container_dimensions;
				panel_found = true;
			}

			break;
		}
	}

	if (!panel_found && panel->get_name ().find ("right") != std::string::npos)
	{
		panel_rect.x = display_width - panel_rect.width;
	}

	auto modal_context = display->get_context ("modal");

	if (modal_context == nullptr)
	{
		return;
	}

	// The popup opens with an empty input, the case-insensitive search on and
	// no result shown yet
	modal_context->set ("quicksearch-case-insensitive", new bool { true });
	modal_context->set ("quicksearch-result-count", new int { -1 });
	modal_context->set ("quicksearch-panel", new std::string { panel->get_name () });

	modal->popup_rect = { panel_rect.x, 0, panel_rect.width, 3 };

	display->show_modal
	(
		"quicksearch",
		L"",
		L"",
		{},
		::Wenv::Display::Palette::Default_color,
		::Wenv::Display::Palette::Default_color,
		::Wenv::Display::Palette::Default_color,
		L""
	);
}

void QuickSearch::draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area)
{
	App::draw (display, path, client_area);

	own_area = client_area;
	redraw (path);
}

void QuickSearch::redraw (const std::string &path)
{
	(void) path;

	if (current_display == nullptr || current_context == nullptr || own_area.width < 1 || own_area.height < 1)
	{
		return;
	}

	auto input = get_input ();
	auto cursor = get_cursor ();
	auto case_insensitive = get_case_insensitive ();
	auto result = current_context->get<int> ("quicksearch-result-count");

	*cursor = (std::max) (0, (std::min) ((int) input->size (), *cursor));

	auto layout = make_quick_search_layout (own_area.width);

	// The whole popup interior is drawn in the highlight variant of the
	// default color: bright background and dark text
	current_display->with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_highlight);
	current_display->print_line (own_area, L"", current_display->PF_ERASE_BACKGROUND);

	// The label before the input box
	print_quick_search_text (*current_display, own_area, 0, 0, L"Search: ");

	// The input box is framed as "[ text ]"; the visible slice shifts so the
	// cursor always stays inside it. The box is drawn in the regular default
	// color, so it stands out against the highlighted popup background and the
	// text cursor (drawn in the default foreground color) stays visible
	auto inner_width = layout.input_width - 4;

	if (inner_width >= 1)
	{
		auto visible_begin = *cursor >= inner_width ? *cursor - inner_width + 1 : 0;
		auto visible_length = (std::min) (inner_width, (std::max) (0, (int) input->size () - visible_begin));
		auto visible = input->substr ((size_t) visible_begin, (size_t) visible_length);

		current_display->with_color (::Wenv::Display::Palette::Default_color);
		print_quick_search_text
		(
			*current_display,
			own_area,
			layout.input_x,
			0,
			L"[ " + visible + std::wstring ((size_t) (inner_width - (int) visible.size ()), L' ') + L" ]"
		);

		current_display->cursor_position = { own_area.x + layout.input_x + 2 + *cursor - visible_begin, own_area.y };
	}
	else
	{
		auto cursor_x = (std::min) (layout.input_x, own_area.width - 1);
		current_display->cursor_position = { own_area.x + cursor_x, own_area.y };
	}

	current_display->is_cursor_visible = true;
	current_display->is_cursor_overwrite = false;

	// The checkbox and the result counter belong to the highlighted popup
	// background, not to the input box
	current_display->with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_highlight);

	if (layout.checkbox_width > 0)
	{
		print_quick_search_text
		(
			*current_display,
			own_area,
			layout.checkbox_x,
			0,
			*case_insensitive ? L"[x] A=a" : L"[ ] A=a"
		);
	}

	if (layout.result_width > 0 && result != nullptr && *result >= 0)
	{
		auto text = std::to_wstring (*result);

		if ((int) text.size () > layout.result_width)
		{
			text.resize ((size_t) layout.result_width);
		}

		print_quick_search_text (*current_display, own_area, layout.result_x, 0, text);
	}

	// Restore the regular default color for whatever is drawn afterwards
	current_display->with_color (::Wenv::Display::Palette::Default_color);
}

bool QuickSearch::run_search ()
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	auto input = get_input ();

	if (input == nullptr)
	{
		return false;
	}

	auto panel_name = current_context->get<std::string> ("quicksearch-panel");
	auto panel = panel_name != nullptr ? current_display->get_context (*panel_name) : nullptr;

	if (panel == nullptr)
	{
		return false;
	}

	auto case_insensitive = get_case_insensitive ();

	// An empty input matches nothing and drops the previous selection; an
	// invalid regex leaves the panel, the selection and the result alone
	auto count = apply_file_list_quick_search (panel, *input, *case_insensitive);

	if (count < 0)
	{
		return false;
	}

	current_context->set ("quicksearch-result-count", new int { count });
	return true;
}

void QuickSearch::refresh_popup ()
{
	if (current_display == nullptr)
	{
		return;
	}

	// Redraw the whole popup (including its boundary) over the refreshed
	// panel contents so the panel redraw cannot overwrite it
	if (current_display->current_modal != nullptr)
	{
		current_display->current_modal->draw (*current_display);
	}
	else
	{
		redraw ("");
	}
}

bool QuickSearch::handle_keydown (unsigned int key, int modifiers)
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	auto input = get_input ();
	auto cursor = get_cursor ();

	*cursor = (std::max) (0, (std::min) ((int) input->size (), *cursor));

	// The flag is consumed by the first keypress whatever it is
	auto fresh = current_context->get<bool> ("modal-text-input-fresh");
	auto is_fresh = fresh != nullptr && *fresh;

	if (fresh != nullptr)
	{
		*fresh = false;
	}

	// Ctrl+F and Alt+S toggle the popup off; Esc and Enter close it and are
	// consumed
	if
	(
		(key == 'F' && (modifiers & 1) && !(modifiers & 4)) ||
		(key == 'S' && (modifiers & 4) && !(modifiers & 1))
	)
	{
		current_display->close_modal ();
		return true;
	}

	if (key == VK_ESCAPE || key == VK_RETURN)
	{
		current_display->close_modal ();
		return true;
	}

	// A bare modifier press neither closes nor changes the popup
	if (is_modifier_key (key))
	{
		return true;
	}

	if (key == VK_BACK && is_fresh)
	{
		// The first backspace empties the whole prefilled input; an input
		// that is already empty leaves the current search results alone
		if (!input->empty ())
		{
			input->clear ();
			*cursor = 0;
			run_search ();
			refresh_popup ();
		}

		return true;
	}
	else if (key == VK_LEFT)
	{
		*cursor = (std::max) (0, *cursor - 1);
		refresh_popup ();
		return true;
	}
	else if (key == VK_RIGHT)
	{
		*cursor = (std::min) ((int) input->size (), *cursor + 1);
		refresh_popup ();
		return true;
	}
	else if (key == VK_BACK)
	{
		if (*cursor > 0)
		{
			input->erase (*cursor - 1, 1);
			(*cursor)--;
			run_search ();
			refresh_popup ();
		}

		return true;
	}
	else if (key == VK_DELETE)
	{
		if (*cursor < (int) input->size ())
		{
			input->erase (*cursor, 1);
			run_search ();
			refresh_popup ();
		}

		return true;
	}

	// A regular character is edited into the input box; every other key (tab,
	// function keys, navigation keys, ctrl shortcuts) falls through, so the
	// popup closes and the key reaches the apps underneath
	auto inserted = insert_typed_chars (key, modifiers, *input, *cursor);

	if (inserted)
	{
		run_search ();
		refresh_popup ();
	}

	return inserted;
}

bool QuickSearch::handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers)
{
	// Only plain left-button clicks act on the popup controls
	if (modifiers & (MOUSE_RIGHT_BUTTON | MOUSE_DOUBLE_CLICK))
	{
		return false;
	}

	if (current_display == nullptr || current_context == nullptr || client_area.width < 1)
	{
		return false;
	}

	auto layout = make_quick_search_layout (client_area.width);

	if (position.y == 0 &&
		layout.checkbox_width > 0 &&
		position.x >= layout.checkbox_x &&
		position.x < layout.checkbox_x + layout.checkbox_width)
	{
		auto case_insensitive = get_case_insensitive ();
		*case_insensitive = !*case_insensitive;

		// The case flag changes which entries match, so the search is applied
		// again with the current input; an empty input has no search to redo
		auto input = get_input ();

		if (input != nullptr && !input->empty ())
		{
			run_search ();
		}

		refresh_popup ();
		return true;
	}

	auto inner_width = layout.input_width - 4;

	if (position.y == 0 &&
		inner_width >= 1 &&
		position.x >= layout.input_x &&
		position.x < layout.input_x + layout.input_width)
	{
		auto input = get_input ();
		auto cursor = get_cursor ();

		*cursor = (std::max) (0, (std::min) ((int) input->size (), *cursor));

		auto visible_begin = *cursor >= inner_width ? *cursor - inner_width + 1 : 0;
		auto rel = position.x - (layout.input_x + 2);
		rel = (std::max) (0, (std::min) (inner_width, rel));

		*cursor = (std::max) (0, (std::min) ((int) input->size (), visible_begin + rel));

		refresh_popup ();
		return true;
	}

	return false;
}

std::wstring * QuickSearch::get_input ()
{
	return current_context->get<std::wstring> ("modal-text-input", [] () { return new std::wstring {}; });
}

int * QuickSearch::get_cursor ()
{
	return current_context->get<int> ("modal-text-input-cursor", [] () { return new int { 0 }; });
}

bool * QuickSearch::get_case_insensitive ()
{
	return current_context->get<bool> ("quicksearch-case-insensitive", [] () { return new bool { true }; });
}

} // namespace Wenv::Apps
