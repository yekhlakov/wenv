#pragma once

#include <string>
#include "../App.h"

namespace Wenv::Apps
{

class FileEditor;

// Toggle the search popup of the file editor display (Ctrl+F, Alt+S or F7):
// the first call shows it just below the status bar over the right half of the
// first text row, a repeated call closes it. Nothing happens outside the text
// view of the editor
void toggle_editor_search (::Wenv::Display::Display *display, ::Wenv::Context *context);

// The search popup of the file editor: the single-line client area holds the
// "Search: " label, the regex input box, the "A=a" case checkbox, the result
// counter and the previous/next/select-all controls. The typed text is kept in
// the "modal" context (along with the cursor, the checkbox state and the result
// count) and is applied as a regular expression to the whole content of the
// file as it changes
class SearchPopup : public App
{
	// The client area the popup was last drawn in
	::Wenv::Display::Rect own_area;

	// The per-parameter accessors to the current context (see the .cpp)
	std::wstring * get_input ();
	int * get_cursor ();
	bool * get_case_insensitive ();

	// The editor the popup was opened for, bound to its context (null when
	// the display holds no editor)
	FileEditor * bind_editor ();

	// Redraw the apps of the editor display under the popup, so the changed
	// selection shows up right away
	void redraw_editor ();

	// Apply the current input to the editor; an invalid regex changes nothing
	bool run_search ();

	// Redraw the editor contents and the popup over them
	void refresh_popup ();

public:
	SearchPopup (const std::wstring &n) : App { n } {}

	virtual void draw (::Wenv::Display::Display &display, const std::string &path, ::Wenv::Display::Rect client_area) override;
	virtual void redraw (const std::string &path) override;
	virtual bool handle_keydown (unsigned int key, int modifiers) override;
	virtual bool handle_click (::Wenv::Display::Rect client_area, ::Wenv::Display::Pos position, int modifiers) override;
};

} // namespace Wenv::Apps
