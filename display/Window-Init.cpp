#include "Window.h"
#include "Display.h"
#include "Modal.h"
#include "Palette.h"
#include "../layout/Grid.h"
#include "../maxy/control/container.h"
#include "../Context.h"
#include "../apps/FuncMenu/FuncMenu.h"

#include "../apps/FileManager/FileList.h"
#include "../apps/FileManager/FileListHeader.h"
#include "../apps/FileManager/FileInfoShort.h"
#include "../apps/FileManager/FileListSelectedFiles.h"
#include "../apps/FileManager/QuickSearch.h"

#include "../apps/FileEditor/Colorizer.h"
#include "../apps/FileEditor/File.h"
#include "../apps/FileEditor/FileEditor.h"
#include "../apps/FileEditor/FileEditorStatusBar.h"
#include "../apps/FileEditor/SearchPopup.h"

#include "../apps/Modal/ModalTitle.h"
#include "../apps/Modal/ModalText.h"
#include "../apps/Modal/ModalTextInput.h"
#include "../apps/Modal/ModalButtons.h"
#include "../apps/Modal/ModalDriveButtons.h"
#include "../apps/Modal/ModalEncodingList.h"

namespace Wenv::Display
{

::Wenv::Layout::Grid *  Window::get_grid (const std::string &n)
{
    if (grids.find (n) == grids.end ())
    {
        return nullptr;
    }

    return grids[n];
}

std::wstring * get_current_directory ()
{
    auto s = new std::wstring { };
    s->resize (2000);
    auto n = GetCurrentDirectory (1999, s->data ());
    s->resize (n);
    return s;
}

// Build the default func menu command list: the single F10 "Exit" command
// closes the current display (or the whole application when it is the only
// display left)
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_default_commands ()
{
	auto commands = new std::vector<::Wenv::Apps::FuncMenuCommand> (12);

	(*commands)[9] = {
		L"Exit",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *)
		{
			if (!display->window->pop_display ())
			{
				DestroyWindow (display->window->hwnd);
			}
			else
			{
				display->window->invalidate_modified ();
			}
		}
	};

	return commands;
}

// Build the default func menu command list of the file editor: the F2 "Save"
// command saves the file in the editing mode only, the F3 "TabSz" command
// cycles the tab width of the editor, the F4 "Hex" command switches the view
// between the text and the hex representation of the file (the command shows
// "Text" while the hex view is displayed, the editor keeps its label and the
// F2 visibility up to date as its mode changes), the F6 command toggles the
// editing mode, the F8 "Encod" command shows the modal selecting the file
// encoding and the F10 "Exit" command closes the editor display (asking what
// to do with the unsaved changes first). The func menu redraws the apps of
// the context after a command has run, so the mode change shows up in the
// editor and its status bar. The alt list holds the destructive Alt+F8
// "ChgEnc" command of the editing mode, the shift list holds its Shift+F2
// "SaveAs" one
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_editor_commands ()
{
	auto commands = make_func_menu_default_commands ();

	(*commands)[1] = {
		L"Save",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::editor_save (display, context);
		}
	};

	(*commands)[2] = {
		L"TabSz",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *)
		{
			::Wenv::Apps::cycle_tab_width (display->get_persistent_context ());
		}
	};

	(*commands)[3] = {
		L"Hex",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::editor_toggle_hex_mode (display, context);
		}
	};

	(*commands)[5] = {
		L"Edit",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::editor_toggle_editing (display, context);
		}
	};

	// F7 opens the search popup of the text view (the same popup Ctrl+F and
	// Alt+S toggle from the editor itself)
	(*commands)[6] = {
		L"Search",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::toggle_editor_search (display, context);
		}
	};

	(*commands)[7] = {
		L"Encod",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_encoding_modal (display, context);
		}
	};

	(*commands)[9] = {
		L"Exit",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::editor_exit (display, context);
		}
	};

	return commands;
}

// Build the alt func menu command list of the file editor: Alt+F8 changes
// the encoding of the text, which loses the characters the selected code page
// cannot represent. The modal is only shown in the editing mode, since the
// change is an edit operation
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_editor_alt_commands ()
{
	auto commands = new std::vector<::Wenv::Apps::FuncMenuCommand> (12);

	(*commands)[7] = {
		L"ChgEnc",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_change_encoding_modal (display, context);
		}
	};

	return commands;
}

// Build the shift func menu command list of the file editor: Shift+F2 saves
// the edited file under another name asked for in the modal. Like the plain
// saving, the command exists only in the editing mode
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_editor_shift_commands ()
{
	auto commands = new std::vector<::Wenv::Apps::FuncMenuCommand> (12);

	(*commands)[1] = {
		L"SaveAs",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::editor_save_as (display, context);
		}
	};

	return commands;
}

// Build the default func menu command list of the file list: in addition to
// the common F10 "Exit" it has the F2 "GoTo" command, which shows the modal
// asking what directory to switch the active panel to (a button per drive in
// the upper row, the path typed into the text input), the F3 "View" and F4
// "Edit" commands, which show the file selected in the panel in the editor -
// either closed for editing or open for it, which its status bar shows as a
// lock, and the F5 "Copy", F6 "Move", F7 "Mkdir" and F8 "Delete" commands,
// which show the modals asking where to copy or move the selected file to,
// what directory to create, or whether to delete the selected file
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_list_commands ()
{
	auto commands = make_func_menu_default_commands ();

	(*commands)[1] = {
		L"GoTo",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_goto_modal (display, context);
		}
	};

	(*commands)[2] = {
		L"View",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_selected_file (display, context, false);
		}
	};

	(*commands)[3] = {
		L"Edit",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_selected_file (display, context, true);
		}
	};

	(*commands)[4] = {
		L"Copy",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_copy_file_modal (display, context, ::Wenv::Apps::get_selected_file_names (context));
		}
	};

	(*commands)[5] = {
		L"Move",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_move_file_modal (display, context, ::Wenv::Apps::get_selected_file_names (context));
		}
	};

	(*commands)[6] = {
		L"Mkdir",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_mkdir_modal (display);
		}
	};

	(*commands)[7] = {
		L"Delete",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_delete_file_modal (display, context, ::Wenv::Apps::get_selected_file_names (context));
		}
	};

	return commands;
}

// Build the shift func menu command list of the file list: the Shift+F4
// "Edit+" command shows the modal asking for the name of the file to open
// for editing, prefilled with the file highlighted in the active panel
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_list_shift_commands ()
{
	auto commands = new std::vector<::Wenv::Apps::FuncMenuCommand> (12);

	(*commands)[3] = {
		L"Edit+",

		[] (::Wenv::Display::Display *display, ::Wenv::Context *context)
		{
			::Wenv::Apps::show_open_file_modal (display, context);
		}
	};

	return commands;
}

// Build the ctrl func menu command list of the file list: the Ctrl+F3 "Name",
// Ctrl+F5 "Write" and Ctrl+F6 "Size" commands sort the active panel by name,
// by last-write date or by size. Requesting the sort key that is already in
// effect flips the ascending/descending order instead
std::vector<::Wenv::Apps::FuncMenuCommand> * make_func_menu_file_list_ctrl_commands ()
{
	auto commands = new std::vector<::Wenv::Apps::FuncMenuCommand> (12);

	(*commands)[2] = {
		L"Name",

		[] (::Wenv::Display::Display *, ::Wenv::Context *context)
		{
			::Wenv::Apps::set_file_list_sort_mode (context, ::Wenv::Apps::FileList::SORT_MODE_NAME);
		}
	};

	(*commands)[4] = {
		L"Write",

		[] (::Wenv::Display::Display *, ::Wenv::Context *context)
		{
			::Wenv::Apps::set_file_list_sort_mode (context, ::Wenv::Apps::FileList::SORT_MODE_DATE);
		}
	};

	(*commands)[5] = {
		L"Size",

		[] (::Wenv::Display::Display *, ::Wenv::Context *context)
		{
			::Wenv::Apps::set_file_list_sort_mode (context, ::Wenv::Apps::FileList::SORT_MODE_SIZE);
		}
	};

	return commands;
}

// Half-dimmed color value: each of the three RGB bytes halved; used for
// the backgrounds of the selected color variants
static int dim_color (int color)
{
	return (color >> 1) & 0x007f7f7f;
}

void Window::initialize ()
{
    // The colorizers of the file editor are selected by the file extension
    ::Wenv::Apps::Colorizers::initialize ();

    // Palette
	/*
    current_palette->colors.push_back ({ 0x000070aa, 0, 0, 0x000070aa }); // default
    current_palette->colors.push_back ({ 0x0030c0ff, 0, 0x0030c0ff, 0x000070aa }); // Active
    current_palette->colors.push_back ({ 0x00004460, 0, 0x00004060, 0x000070aa }); // Dark
    current_palette->colors.push_back ({ 0x0000aaaa, 0, 0x00006066, 0x000070aa }); // Quote aka String
    current_palette->colors.push_back ({ 0x008877aa, 0, 0x00554466, 0x000070aa }); // Number
    current_palette->colors.push_back ({ 0x00667788, 0, 0x00334455, 0x000070aa }); // Alter aka Define
    current_palette->colors.push_back ({ 0x000040aa, 0, 0x00003099, 0x000070aa }); // Warning
	*/

    int bg = 0x000070aa;

    current_palette->colors.push_back ({ bg, 0, 0, bg, bg, dim_color (bg) }); // default
    current_palette->colors.push_back ({ 0x0000ccff, 0, 0x0000ccff, bg, 0x0000ccff, dim_color (bg) }); // Active
    current_palette->colors.push_back ({ 0x00004466, 0, 0x00004466, bg, 0x00004466, dim_color (bg) }); // Dark
    current_palette->colors.push_back ({ 0x0000bbaa, 0, 0x00005540, bg, 0x0000bbaa, dim_color (bg) }); // Quote aka String
    current_palette->colors.push_back ({ 0x00995566, 0, 0x00663344, bg, 0x00995566, dim_color (bg) }); // Number
    current_palette->colors.push_back ({ 0x00778899, 0, 0x00445055, bg, 0x00778899, dim_color (bg) }); // Alter aka Define
    current_palette->colors.push_back ({ 0x000070ff, 0, 0x00000077, bg, 0x000070ff, dim_color (bg) }); // Warning

    current_palette->named_colors.insert ({ Palette::Default_color, 0 });
    current_palette->named_colors.insert ({ Palette::Active_element_color, 1 });
    current_palette->named_colors.insert ({ Palette::Dark_element_color, 2 });
    current_palette->named_colors.insert ({ Palette::Quote_element_color, 3 });
    current_palette->named_colors.insert ({ Palette::Number_element_color, 4 });
    current_palette->named_colors.insert ({ Palette::Alter_element_color, 5 });
    current_palette->named_colors.insert ({ Palette::Warning_element_color, 6 });


    auto func_menu = new ::Wenv::Apps::FuncMenu { L"MAIN MENU" };

    //--------------------------------------------------------------------------------------
    // File manager display
    //--------------------------------------------------------------------------------------

    {
        auto d = new Display { L"File manager" };

        auto grid = new ::Wenv::Layout::Grid {};
        grids.insert ({ "file-manager", grid });

        d->grid = grid;

        // The parent context shared by both panels: it holds the default
        // func menu command list (F3/F4 show the selected file in the editor,
        // F10 exits the application), the shift one (Shift+F4 opens the file
        // name modal) and the ctrl one (Ctrl+F3/F5/F6 sort the active panel)
        auto main_context = d->add_context (new ::Wenv::Context { "file-manager" });
        main_context->set ("func_menu.default", make_func_menu_file_list_commands ());
        main_context->set ("func_menu.shift", make_func_menu_file_list_shift_commands ());
        main_context->set ("func_menu.ctrl", make_func_menu_file_list_ctrl_commands ());

        auto left_context = d->add_context (new ::Wenv::Context { "file-manager-left-panel" });
        left_context->parent = main_context;
        left_context->set ("pwd", get_current_directory ());
        auto right_context = d->add_context (new ::Wenv::Context { "file-manager-right-panel" });
        right_context->parent = main_context;
        right_context->set ("pwd", get_current_directory ());
        d->focused_context = left_context;

        auto medium_panel = new ::Wenv::Layout::Grid {};
        {
            grids.insert ({ "file-manager-medium-panel", medium_panel });

            medium_panel->add_row (1, 1, 0);
            medium_panel->add_row (3, 666, 0);
            medium_panel->add_row (1, 1, 0);
            medium_panel->add_row (3, 3, 0);
            medium_panel->add_column (0, 0, 50.);
            medium_panel->add_column (0, 0, 50.);

            medium_panel->is_exclusive = false;

            auto c0 = d->add_app (new ::Wenv::Apps::FileListHeader { L"h" });
            auto c1 = d->add_app (new ::Wenv::Apps::FileList { L"1" });
            auto c2 = d->add_app (new ::Wenv::Apps::FileList { L"2" });
            auto c3 = d->add_app (new ::Wenv::Apps::FileInfoShort { L"i" });
            auto c4 = d->add_app (new ::Wenv::Apps::FileListSelectedFiles { L"s" });
            d->add_app (func_menu);

            left_context->set ("app-group", new std::vector<::Wenv::Apps::App *> { c0, c1, c2, c3, c4, func_menu });
            right_context->set ("app-group", new std::vector<::Wenv::Apps::App *> { c0, c1, c2, c3, c4, func_menu });
            left_context->set ("focused-app", c1);
            right_context->set ("focused-app", c1);
            left_context->set ("focused-path", new std::string { "root.0.1" });
            right_context->set ("focused-path", new std::string { "root.1.1" });
	    left_context->set ("func-menu", func_menu);
	    right_context->set ("func-menu", func_menu);


            medium_panel->add_block ({ 0, 0, 2, 1 }, -1, nullptr, c0);
            medium_panel->add_block ({ 0, 1, 1, 1 }, 1, nullptr, c1);
            medium_panel->add_block ({ 1, 1, 1, 1 }, 1, nullptr, c2);
            // The selected files strip: a borderless full-width block, so its
            // contents may overwrite the boundary between the file lists and
            // the file info panel
            medium_panel->add_block ({ 0, 2, 2, 1 }, -1, nullptr, c4);
            medium_panel->add_block ({ 0, 3, 2, 1 }, 1, nullptr, c3);
        }

        grid->add_row (0, 666, 0.0);
        grid->add_row (1, 1, 0.0);
        grid->add_column (0, 0, 50.0);
        grid->add_column (0, 0, 50.0);
        grid->is_exclusive = true;

        grid->add_block ({ 0, 0, 1, 1 }, 2, medium_panel, nullptr, left_context);
        grid->add_block ({ 1, 0, 1, 1 }, 2, medium_panel, nullptr, right_context);
        // The func menu block must carry the main context: the enclosing grid
        // has none, so without it the menu draws with no context and shows
        // only the bare key numbers
        grid->add_block ({ 0, 1, 2, 1 }, -1, nullptr, func_menu, main_context);

        add_display("file-manager", d);

        // The modal box slots: the apps attached to its grid blocks draw the
        // modal title, the modal text and the modal buttons from the shared
        // "modal" context, so the modal itself carries no content
        d->add_context (new ::Wenv::Context { "modal" });
        auto modal_title = d->add_app (new ::Wenv::Apps::ModalTitle { L"modal-title" });
        auto modal_text = d->add_app (new ::Wenv::Apps::ModalText { L"modal-text" });
        auto modal_text_input = d->add_app (new ::Wenv::Apps::ModalTextInput { L"modal-text-input" });
        auto modal_buttons = d->add_app (new ::Wenv::Apps::ModalButtons { L"modal-buttons" });

        // The quicksearch popup of the file lists: a compact single-block
        // modal drawn over the panel it was opened for
        auto quick_search = d->add_app (new ::Wenv::Apps::QuickSearch { L"quicksearch" });
        d->add_modal ("quicksearch", new ::Wenv::Display::Modal { quick_search });

        auto test_modal = new ::Wenv::Display::Modal {
            modal_title,
            modal_text,
            modal_buttons
        };
        d->add_modal ("test", test_modal);

        // A test modal that is always displayed on top of the display contents
        std::vector<::Wenv::Display::ModalButton> buttons {
            { L"OK", nullptr }
        };
        d->show_modal (
            "test",
            L"Test modal",
            L"This is a test modal. It is drawn on top of the display contents, centered in the window.",
            buttons
        );

        // The text input modal shared by the commands that ask for a name of
        // a file: its middle block holds the text input box (with the text
        // block above it) instead of the plain text block. The modal boxes
        // are interchangeable containers: their contents (title, text,
        // buttons and the text input) are supplied by the command showing one
        auto input_modal = new ::Wenv::Display::Modal {
            modal_title,
            modal_text_input,
            modal_buttons
        };
        input_modal->has_input_line = true;
        d->add_modal ("text-input", input_modal);

        // The "go to directory" modal: an extra block under the title holds
        // the drive buttons row, the middle block is the text input one
        auto modal_drive_buttons = d->add_app (new ::Wenv::Apps::ModalDriveButtons { L"modal-drive-buttons" });

        auto goto_modal = new ::Wenv::Display::Modal {
            modal_title,
            modal_text_input,
            modal_buttons,
            ::Wenv::Display::Palette::Active_element_color,
            ::Wenv::Display::Palette::Default_color,
            ::Wenv::Display::Palette::Default_color,
            true,
            modal_drive_buttons
        };
        d->add_modal ("goto", goto_modal);

        // The warning modal reporting a failed file operation: the plain
        // text one, drawn in the warning color by the command that shows it
        d->add_modal ("warning", new ::Wenv::Display::Modal { modal_title, modal_text, modal_buttons });
    }

    //--------------------------------------------------------------------------------------
    // File viewer/editor display
    //--------------------------------------------------------------------------------------
    {
        auto d = new Display { L"File Editor Viewer" };

        auto grid = new ::Wenv::Layout::Grid {};
        grids.insert ({ "file-editor-viewer", grid });

        grid->add_row (1, 1, 0.0);
        grid->add_row (1, 666, 0.0);
        grid->add_row (1, 1, 0.0);
        grid->add_column (0, 0, 100.);
        grid->is_exclusive = true;

        auto status = d->add_app (new ::Wenv::Apps::FileEditorStatusBar { L"File Editor status" });
        auto editor = d->add_app (new ::Wenv::Apps::FileEditor { L"File Editor" });
        d->add_app (func_menu);

        grid->add_block ({ 0,0,1,1 }, -1, nullptr, status);
        grid->add_block ({ 0,1,1,1 }, -1, nullptr, editor);
        grid->add_block ({ 0,2,1,1 }, -1, nullptr, func_menu);
        grid->context = d->add_context (new ::Wenv::Context { "file-editor" });
        d->focused_context = grid->context;
        grid->context->set ("focused-app", editor);
        grid->context->set ("app-group", new std::vector<::Wenv::Apps::App *> { status, editor, func_menu });
        grid->context->set ("focused-path", new std::string { "root.1" });
        grid->context->set ("status-bar", status);
	grid->context->set ("func-menu", func_menu);

	// The default command list of the editor: F2 saves the file in the
	// editing mode, F3 cycles the tab width, F6 toggles the editing mode,
	// F7 opens the search popup, F10 exits the display. The alt list holds
	// the Alt+F8 encoding change, the shift list the Shift+F2 "Save as"
	// command
	grid->context->set ("func_menu.default", make_func_menu_file_editor_commands ());
	grid->context->set ("func_menu.alt", make_func_menu_file_editor_alt_commands ());
	grid->context->set ("func_menu.shift", make_func_menu_file_editor_shift_commands ());

        d->grid = grid;

        // The guard modal of the editor: the apps attached to its grid blocks
        // draw the modal title, the modal text and the modal buttons from the
        // shared "modal" context, so the modal itself carries no content
        d->add_context (new ::Wenv::Context { "modal" });
        auto modal_title = d->add_app (new ::Wenv::Apps::ModalTitle { L"modal-title" });
        auto modal_text = d->add_app (new ::Wenv::Apps::ModalText { L"modal-text" });
        auto modal_buttons = d->add_app (new ::Wenv::Apps::ModalButtons { L"modal-buttons" });

        d->add_modal ("guard", new ::Wenv::Display::Modal { modal_title, modal_text, modal_buttons });

        // The "Save as" modal: its middle block holds the text input box
        // (with the text block above it) instead of the plain text block
        auto modal_text_input = d->add_app (new ::Wenv::Apps::ModalTextInput { L"modal-text-input" });

        auto save_as_modal = new ::Wenv::Display::Modal { modal_title, modal_text_input, modal_buttons };
        save_as_modal->has_input_line = true;
        d->add_modal ("save-as", save_as_modal);

        // The encoding modal: its middle block is the scrollable encoding
        // list, the title and the cancel button are the shared editor ones
        auto modal_encoding_list = d->add_app (new ::Wenv::Apps::ModalEncodingList { L"modal-encoding-list" });
        d->add_modal ("encoding", new ::Wenv::Display::Modal { modal_title, modal_encoding_list, modal_buttons });

        // The destructive change encoding modal: the same kind of list in the
        // warning color, drawing its own app instance so the mode of one
        // modal never affects the other
        auto modal_change_encoding_list = d->add_app (new ::Wenv::Apps::ModalEncodingList { L"modal-change-encoding-list" });
        d->add_modal
        (
            "change-encoding",
            new ::Wenv::Display::Modal
            {
                modal_title,
                modal_change_encoding_list,
                modal_buttons,
                ::Wenv::Display::Palette::Warning_element_color,
                ::Wenv::Display::Palette::Warning_element_color,
                ::Wenv::Display::Palette::Warning_element_color
            }
        );

        // The search popup of the text view: a compact single-block modal
        // positioned by the toggle command just below the status bar
        auto search_popup = d->add_app (new ::Wenv::Apps::SearchPopup { L"search-popup" });
        d->add_modal ("search", new ::Wenv::Display::Modal { search_popup });

        add_display ("file-editor", d);
    }

    set_display ("file-manager");
}
}
