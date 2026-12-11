#include <array>
#include <cctype>
#include <cwctype>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>
#include "../../display/Palette.h"
#include "Colorizer.h"
#include "Colorizers/JsonColorizer.h"
#include "Colorizers/XmlColorizer.h"

namespace Wenv::Apps::Colorizers
{

// The dummy colorizer used for testing the plumbing: it splits every line
// into words separated by whitespace and gives each word a color cyclically,
// and it paints the C-style block comments (which may span several lines) with
// the dark color. The whitespace between words keeps the default color
class DummyColorizer : public Colorizer
{
public:
	std::vector<ColorRange> colorize (const std::string &line, const ColorRange *previous_range) override
	{
		static const std::array<const char *, 4> colors
		{
			::Wenv::Display::Palette::Quote_element_color,
			::Wenv::Display::Palette::Number_element_color,
			::Wenv::Display::Palette::Alter_element_color,
			::Wenv::Display::Palette::Warning_element_color
		};

		static const std::array<ColorRangeType, 4> types
		{
			ColorRangeType::quote,
			ColorRangeType::number,
			ColorRangeType::keyword,
			ColorRangeType::plain
		};

		std::vector<ColorRange> ranges;
		auto length = (int) line.size ();
		auto pos = 0;
		auto index = 0;

		// Give the word in [start, end) the next of the cycling colors
		auto add_word = [&] (int start, int end)
		{
			ColorRange range;
			range.start = start;
			range.length = end - start;
			range.type = types[index % types.size ()];
			range.color = colors[index % colors.size ()];
			ranges.push_back (range);
			index++;
		};

		// A block comment the previous line leaves open covers the beginning
		// of this line up to its closing marker, or the whole line
		if (previous_range != nullptr
			&& previous_range->continues_to_next
			&& previous_range->type == ColorRangeType::comment)
		{
			auto close = line.find ("*/");

			ColorRange range;
			range.start = 0;
			range.length = close == std::string::npos ? length : (int) close + 2;
			range.type = ColorRangeType::comment;
			range.color = ::Wenv::Display::Palette::Dark_element_color;
			range.continues_from_previous = true;
			range.continues_to_next = close == std::string::npos;
			ranges.push_back (range);

			if (close == std::string::npos)
			{
				return ranges;
			}

			pos = (int) close + 2;
		}

		while (pos < length)
		{
			// Skip the whitespace between words: it keeps the default color
			while (pos < length && std::isspace ((unsigned char) line[pos]))
			{
				pos++;
			}

			if (pos >= length)
			{
				break;
			}

			// The end of the current word and the first comment opener from
			// the word start
			auto word_end = pos;

			while (word_end < length && !std::isspace ((unsigned char) line[word_end]))
			{
				word_end++;
			}

			auto comment = line.find ("/*", (size_t) pos);

			// No comment starts within the word: the word takes the next color
			if (comment == std::string::npos || comment >= (size_t) word_end)
			{
				add_word (pos, word_end);
				pos = word_end;
				continue;
			}

			// The part of the word before the opener is a word of its own
			if ((int) comment > pos)
			{
				add_word (pos, (int) comment);
				pos = (int) comment;
				continue;
			}

			// The comment from the opener to its closing marker, or to the
			// end of the line when the comment goes on
			auto close = line.find ("*/", (size_t) comment + 2);

			ColorRange range;
			range.start = (int) comment;
			range.length = close == std::string::npos
				? length - (int) comment
				: (int) close + 2 - (int) comment;
			range.type = ColorRangeType::comment;
			range.color = ::Wenv::Display::Palette::Dark_element_color;
			range.continues_to_next = close == std::string::npos;
			ranges.push_back (range);

			if (close == std::string::npos)
			{
				return ranges;
			}

			pos = (int) close + 2;
		}

		return ranges;
	}
};

// The colorizers of the registered file extensions, shared by all the files;
// a file resets the colorizer of its extension when it opens
static std::unordered_map<std::wstring, std::unique_ptr<Colorizer>> & registry ()
{
	static std::unordered_map<std::wstring, std::unique_ptr<Colorizer>> colorizers;

	return colorizers;
}

void initialize ()
{
	auto &colorizers = registry ();

	if (!colorizers.empty ())
	{
		return;
	}

	// The dummy colorizer stands in for the real ones for the time being
	for (auto extension : { L".txt", L".log", L".md", L".cpp", L".h" })
	{
		colorizers.emplace (extension, std::make_unique<DummyColorizer> ());
	}

	// The JSON files use the real JSON colorizer
	colorizers.emplace (L".json", std::make_unique<JsonColorizer> ());

	// The XML files and the popular formats built on XML
	for (auto extension : {
		L".xml", L".axml", L".vcxproj", L".vcproj", L".csproj", L".vbproj",
		L".fsproj", L".props", L".targets", L".filters", L".user", L".nuspec",
		L".resx", L".xaml", L".manifest", L".appxmanifest", L".config",
		L".xsd", L".xsl", L".xslt", L".wsdl", L".svg", L".plist", L".iml",
		L".rss", L".atom", L".pom" })
	{
		colorizers.emplace (extension, std::make_unique<XmlColorizer> ());
	}
}

// The lowercased extension of the given path including the leading dot; empty
// when the file name has none
static std::wstring extension_of (const std::wstring &path)
{
	auto separator = path.find_last_of (L"\\/");
	auto dot = path.find_last_of (L'.');

	// A dot before the last separator belongs to a directory name
	if (dot == std::wstring::npos || (separator != std::wstring::npos && dot < separator))
	{
		return {};
	}

	auto extension = path.substr (dot);

	for (auto &ch : extension)
	{
		ch = (wchar_t) std::towlower (ch);
	}

	return extension;
}

Colorizer * colorizer_for_path (const std::wstring &path)
{
	auto &colorizers = registry ();
	auto it = colorizers.find (extension_of (path));

	return it == colorizers.end () ? nullptr : it->second.get ();
}

} // namespace Wenv::Apps::Colorizers
