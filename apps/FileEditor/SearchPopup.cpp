#include <algorithm>
#include <format>
#include <iterator>
#include <string>
#include <Windows.h>
#include "../../display/Display.h"
#include "../../display/Modal.h"
#include "../../display/Palette.h"
#include "../../Context.h"
#include "FileEditor.h"
#include "SearchPopup.h"

namespace Wenv::Apps
{

// The width of the "Search: " label in front of the input box
static constexpr int SEARCH_LABEL_WIDTH = 8;

// The widths of the "[x] A=a" checkbox, the result text and the controls
static constexpr int SEARCH_CHECKBOX_WIDTH = 7;
static constexpr int SEARCH_RESULT_WIDTH = 9;
static constexpr int SEARCH_PREV_WIDTH = 1;
static constexpr int SEARCH_NEXT_WIDTH = 1;
static constexpr int SEARCH_ALL_WIDTH = 3;

// The positions of the search popup parts within its single-line client area
struct SearchPopup_layout
{
	int input_x = SEARCH_LABEL_WIDTH;
	int input_width = 0;
	int checkbox_x = 0;
	int checkbox_width = 0;
	int result_x = 0;
	int result_width = 0;
	int prev_x = 0;
	int next_x = 0;
	int all_x = 0;
};

// Lay the input box, the checkbox, the result text and the controls out from
// left to right; the parts that no longer fit as the popup narrows are dropped
// starting from the controls
static SearchPopup_layout make_search_layout (int width)
{
	SearchPopup_layout layout;
	auto right = width;

	if (right >= SEARCH_LABEL_WIDTH + 20)
	{
		layout.all_x = right - SEARCH_ALL_WIDTH;
		right = layout.all_x - 1;
		layout.next_x = right - SEARCH_NEXT_WIDTH;
		right = layout.next_x - 1;
		layout.prev_x = right - SEARCH_PREV_WIDTH;
		right = layout.prev_x - 1;
	}

	if (right >= SEARCH_LABEL_WIDTH + 12)
	{
		layout.result_width = SEARCH_RESULT_WIDTH;
		layout.result_x = right - layout.result_width;
		right = layout.result_x - 1;
	}

	if (right >= SEARCH_LABEL_WIDTH + 8)
	{
		layout.checkbox_width = SEARCH_CHECKBOX_WIDTH;
		layout.checkbox_x = right - layout.checkbox_width;
		right = layout.checkbox_x - 1;
	}

	layout.input_width = (std::max) (0, right - layout.input_x);
	return layout;
}

// Print the given text at the offset inside the client area, clipping it to
// the client area right edge
static void print_search_text (::Wenv::Display::Display &display, ::Wenv::Display::Rect area, int dx, int dy, const std::wstring &text)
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

void toggle_editor_search (::Wenv::Display::Display *display, ::Wenv::Context *context)
{
	if (display == nullptr || context == nullptr)
	{
		return;
	}

	auto modal = display->get_modal ("search");

	if (modal == nullptr)
	{
		return;
	}

	// A repeated Ctrl+F, Alt+S or F7 hides the popup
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

	// The search belongs to the text view of an open file
	if (editor_full_path (context).empty ())
	{
		return;
	}

	auto editor = dynamic_cast<FileEditor *> (context->get<App> ("focused-app"));

	if (editor == nullptr || editor->is_hex_mode ())
	{
		return;
	}

	auto display_height = (int) display->data.size ();
	auto display_width = display_height > 0 ? (int) display->data[0].size () : 0;

	if (display_width < 2 || display_height < 3)
	{
		return;
	}

	auto modal_context = display->get_context ("modal");

	if (modal_context == nullptr)
	{
		return;
	}

	// The popup opens with an empty input, the case-insensitive search on and
	// no result shown yet
	modal_context->set ("search-case-insensitive", new bool { true });
	modal_context->set ("search-result-count", new int { -1 });

	// The matches and the selection of the previous search are dropped, since
	// the new one starts with an empty pattern
	editor->search_clear ();

	// The right half of the first text row: just below the status bar, so the
	// top-left corner of the edited text stays unoccluded
	modal->popup_rect = { display_width / 2, 1, display_width / 2, 3 };

	display->show_modal
	(
		"search",
		L"",
		L"",
		{},
		::Wenv::Display::Palette::Default_color,
		::Wenv::Display::Palette::Default_color,
		::Wenv::Display::Palette::Default_color,
		L""
	);
}

void SearchPopup::draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area)
{
	App::draw (display, path, client_area);

	own_area = client_area;
	redraw (path);
}

void SearchPopup::redraw (const std::string &path)
{
	(void) path;

	if (current_display == nullptr || current_context == nullptr || own_area.width < 1 || own_area.height < 1)
	{
		return;
	}

	auto input = get_input ();
	auto cursor = get_cursor ();
	auto case_insensitive = get_case_insensitive ();
	auto result = current_context->get<int> ("search-result-count");

	*cursor = (std::max) (0, (std::min) ((int) input->size (), *cursor));

	auto layout = make_search_layout (own_area.width);

	// The whole popup interior is drawn in the highlight variant of the
	// default color: bright background and dark text
	current_display->with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_highlight);
	current_display->print_line (own_area, L"", current_display->PF_ERASE_BACKGROUND);

	// The label before the input box
	print_search_text (*current_display, own_area, 0, 0, L"Search: ");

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
		print_search_text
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

	// The checkbox, the result counter and the controls belong to the
	// highlighted popup background, not to the input box
	current_display->with_color (::Wenv::Display::Palette::Default_color, ::Wenv::Display::Palette::Variant_highlight);

	if (layout.checkbox_width > 0)
	{
		print_search_text
		(
			*current_display,
			own_area,
			layout.checkbox_x,
			0,
			*case_insensitive ? L"[x] A=a" : L"[ ] A=a"
		);
	}

	// The result is the current match number and the total count, or the
	// "Not found" note; right-aligned within its own field
	if (layout.result_width > 0 && result != nullptr && *result >= 0)
	{
		auto editor = bind_editor ();
		auto text = std::wstring {};

		if (*result == 0)
		{
			text = L"Not found";
		}
		else if (editor != nullptr)
		{
			text = std::format (L"{} / {}", editor->search_current_index () + 1, *result);
		}

		if ((int) text.size () > layout.result_width)
		{
			text.resize ((size_t) layout.result_width);
		}

		auto result_x = layout.result_x + layout.result_width - (int) text.size ();
		print_search_text (*current_display, own_area, result_x, 0, text);
	}

	// The controls: the previous and the next match, and the whole-match
	// selection; every one is a single cell except the select-all button
	if (layout.all_x > 0)
	{
		print_search_text (*current_display, own_area, layout.prev_x, 0, L"\u2191");
		print_search_text (*current_display, own_area, layout.next_x, 0, L"\u2193");
		print_search_text (*current_display, own_area, layout.all_x, 0, L"All");
	}

	// Restore the regular default color for whatever is drawn afterwards
	current_display->with_color (::Wenv::Display::Palette::Default_color);
}

bool SearchPopup::run_search ()
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	auto editor = bind_editor ();
	auto input = get_input ();
	auto case_insensitive = get_case_insensitive ();

	if (editor == nullptr || input == nullptr || case_insensitive == nullptr)
	{
		return false;
	}

	// An empty input drops the selection of the last search and shows no result
	if (input->empty ())
	{
		editor->search_clear ();
		current_context->set ("search-result-count", new int { -1 });
		return true;
	}

	// An invalid regex leaves the matches, the selection and the result alone
	auto count = editor->search_run (*input, *case_insensitive);

	if (count < 0)
	{
		return false;
	}

	current_context->set ("search-result-count", new int { count });
	return true;
}

void SearchPopup::redraw_editor ()
{
	if (current_display == nullptr)
	{
		return;
	}

	auto context = current_display->get_context ("file-editor");

	if (context == nullptr)
	{
		return;
	}

	auto apps = context->get<std::vector<App *>> ("app-group");
	auto path = context->get<std::string> ("focused-path");

	if (apps == nullptr)
	{
		return;
	}

	for (auto app : *apps)
	{
		app->with_context (context)->redraw (path != nullptr ? *path : std::string {});
	}
}

void SearchPopup::refresh_popup ()
{
	if (current_display == nullptr)
	{
		return;
	}

	// Redraw the editor under the popup first, then the whole popup over the
	// refreshed contents so the editor redraw cannot overwrite it
	redraw_editor ();

	if (current_display->current_modal != nullptr)
	{
		current_display->current_modal->draw (*current_display);
	}
	else
	{
		redraw ("");
	}
}

bool SearchPopup::handle_keydown (unsigned int key, int modifiers)
{
	if (current_display == nullptr || current_context == nullptr)
	{
		return false;
	}

	constexpr int ctrl = 1;
	constexpr int alt = 4;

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

	// The keys that have opened the popup toggle it off; Enter and Escape
	// close it as well
	if
	(
		(key == 'F' && (modifiers & ctrl) && !(modifiers & alt)) ||
		(key == 'S' && (modifiers & alt) && !(modifiers & ctrl)) ||
		key == VK_F7 || key == VK_RETURN || key == VK_ESCAPE
	)
	{
		current_display->close_modal ();
		return true;
	}

	// A bare modifier press neither closes nor changes the popup
	if (is_modifier_key (key))
	{
		return true;
	}

	// Up and Down step through the matches of the current search
	if (key == VK_UP || key == VK_DOWN)
	{
		auto editor = bind_editor ();

		if (editor != nullptr)
		{
			editor->search_step (key == VK_UP ? -1 : 1);
		}

		refresh_popup ();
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

bool SearchPopup::handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers)
{
	// Only plain left-button clicks act on the popup controls
	if (modifiers & (MOUSE_RIGHT_BUTTON | MOUSE_DOUBLE_CLICK))
	{
		return false;
	}

	if (current_display == nullptr || current_context == nullptr || client_area.width < 1 || position.y != 0)
	{
		return false;
	}

	auto layout = make_search_layout (client_area.width);

	// A click on the checkbox flips the case flag and re-runs the search
	if (layout.checkbox_width > 0 &&
		position.x >= layout.checkbox_x &&
		position.x < layout.checkbox_x + layout.checkbox_width)
	{
		auto case_insensitive = get_case_insensitive ();
		*case_insensitive = !*case_insensitive;

		auto input = get_input ();

		if (input != nullptr && !input->empty ())
		{
			run_search ();
		}

		refresh_popup ();
		return true;
	}

	// The select-all control makes every match a selected range and closes
	// the popup
	if (layout.all_x > 0 &&
		position.x >= layout.all_x &&
		position.x < layout.all_x + SEARCH_ALL_WIDTH)
	{
		auto editor = bind_editor ();

		if (editor != nullptr)
		{
			editor->search_select_all ();
		}

		current_display->close_modal ();
		return true;
	}

	if (layout.all_x > 0 &&
		position.x >= layout.prev_x &&
		position.x < layout.prev_x + SEARCH_PREV_WIDTH)
	{
		auto editor = bind_editor ();

		if (editor != nullptr)
		{
			editor->search_step (-1);
		}

		refresh_popup ();
		return true;
	}

	if (layout.all_x > 0 &&
		position.x >= layout.next_x &&
		position.x < layout.next_x + SEARCH_NEXT_WIDTH)
	{
		auto editor = bind_editor ();

		if (editor != nullptr)
		{
			editor->search_step (1);
		}

		refresh_popup ();
		return true;
	}

	// A click inside the input box moves the text cursor
	auto inner_width = layout.input_width - 4;

	if (inner_width >= 1 &&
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

std::wstring * SearchPopup::get_input ()
{
	return current_context->get<std::wstring> ("modal-text-input", [] () { return new std::wstring {}; });
}

int * SearchPopup::get_cursor ()
{
	return current_context->get<int> ("modal-text-input-cursor", [] () { return new int { 0 }; });
}

bool * SearchPopup::get_case_insensitive ()
{
	return current_context->get<bool> ("search-case-insensitive", [] () { return new bool { true }; });
}

FileEditor * SearchPopup::bind_editor ()
{
	if (current_display == nullptr)
	{
		return nullptr;
	}

	auto context = current_display->get_context ("file-editor");

	if (context == nullptr)
	{
		return nullptr;
	}

	auto editor = dynamic_cast<FileEditor *> (context->get<App> ("focused-app"));

	if (editor != nullptr)
	{
		editor->with_context (context);
	}

	return editor;
}

} // namespace Wenv::Apps
