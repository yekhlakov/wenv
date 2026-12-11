#include <cctype>
#include <string>
#include <vector>
#include "../../../display/Palette.h"
#include "../../../maxy/strings.h"
#include "JsonColorizer.h"

namespace Wenv::Apps::Colorizers
{

static bool is_keyword_char (char c)
{
	return std::isalpha ((unsigned char) c);
}

static const char * color_for_state (JsonColorizer::State state)
{
	// The colors are taken from the palette semantic names
	switch (state)
	{
		case JsonColorizer::State::String:  return ::Wenv::Display::Palette::Quote_element_color;
		case JsonColorizer::State::Keyword: return ::Wenv::Display::Palette::Active_element_color;
		case JsonColorizer::State::Number:  return ::Wenv::Display::Palette::Number_element_color;
		default:                             return ::Wenv::Display::Palette::Default_color;
	}
}

static ColorRangeType type_for_state (JsonColorizer::State state)
{
	switch (state)
	{
		case JsonColorizer::State::String:  return ColorRangeType::quote;
		case JsonColorizer::State::Keyword: return ColorRangeType::keyword;
		case JsonColorizer::State::Number:  return ColorRangeType::number;
		default:                             return ColorRangeType::plain;
	}
}

void JsonColorizer::flush_range (std::vector<ColorRange> &ranges, State state, int start, int end, bool continues_from_previous)
{
	if (end <= start)
	{
		return;
	}

	ColorRange range;
	range.start = start;
	range.length = end - start;
	range.type = type_for_state (state);
	range.color = color_for_state (state);
	range.continues_from_previous = continues_from_previous;
	range.continues_to_next = false;
	ranges.push_back (range);
}

// Scan a number token starting at pos; returns the position after the number,
// or start when no valid number is found
static int scan_number (const std::string &line, int start, int length)
{
	auto pos = start;

	// Optional sign
	if (pos < length && (line[pos] == '+' || line[pos] == '-'))
	{
		pos++;
	}

	bool has_digit = false;

	// Integer part digits
	while (pos < length && std::isdigit ((unsigned char) line[pos]))
	{
		pos++;
		has_digit = true;
	}

	// Fractional part
	if (pos < length && line[pos] == '.')
	{
		pos++;

		while (pos < length && std::isdigit ((unsigned char) line[pos]))
		{
			pos++;
			has_digit = true;
		}
	}

	// Exponent part
	if (has_digit && pos < length && (line[pos] == 'e' || line[pos] == 'E'))
	{
		auto exp_pos = pos;
		pos++;

		if (pos < length && (line[pos] == '+' || line[pos] == '-'))
		{
			pos++;
		}

		bool has_exp_digit = false;

		while (pos < length && std::isdigit ((unsigned char) line[pos]))
		{
			pos++;
			has_exp_digit = true;
		}

		// An exponent without digits is not part of the number
		if (!has_exp_digit)
		{
			pos = exp_pos;
		}
	}

	if (!has_digit)
	{
		return start;
	}

	// Validate the collected token using the maxy string helpers
	auto token = line.substr (start, pos - start);
	auto check = token;

	// is_int/is_float may not accept a leading '+', so strip it for validation
	if (!check.empty () && check[0] == '+')
	{
		check = check.substr (1);
	}

	if (!maxy::strings::is_int (check) && !maxy::strings::is_float (check))
	{
		return start;
	}

	return pos;
}

std::vector<ColorRange> JsonColorizer::colorize (const std::string &line, const ColorRange *previous_range)
{
	std::vector<ColorRange> ranges;

	auto length = (int) line.size ();
	auto pos = 0;

	State state = State::Default;
	bool continues_from_previous = false;

	// Continue the unterminated string (or a default range) from the previous line
	if (previous_range != nullptr && previous_range->continues_to_next)
	{
		if (previous_range->type == ColorRangeType::quote)
		{
			state = State::String;
			continues_from_previous = true;
		}
		else if (previous_range->type == ColorRangeType::plain)
		{
			state = State::Default;
			continues_from_previous = true;
		}
	}

	int token_start = 0;

	// When continuing a string from the previous line, scan until its end
	if (state == State::String)
	{
		token_start = 0;
		bool escaped = false;
		bool closed = false;

		while (pos < length)
		{
			auto c = line[pos];
			pos++;

			if (escaped)
			{
				escaped = false;
				continue;
			}

			if (c == '\\')
			{
				escaped = true;
				continue;
			}

			if (c == '"')
			{
				// The closing quote ends the string range
				closed = true;
				break;
			}
		}

		flush_range (ranges, State::String, token_start, pos, continues_from_previous);

		if (!closed)
		{
			// The whole (possibly empty) rest of the line is an unterminated string
			if (ranges.empty ())
			{
				ColorRange range;
				range.start = 0;
				range.length = 0;
				range.type = ColorRangeType::quote;
				range.color = ::Wenv::Display::Palette::Quote_element_color;
				range.continues_from_previous = continues_from_previous;
				range.continues_to_next = true;
				ranges.push_back (range);
			}
			else
			{
				ranges.back ().continues_to_next = true;
			}

			return ranges;
		}

		state = State::Default;
		continues_from_previous = false;
		token_start = pos;
	}

	// Main scanning loop: process the line from the current position
	while (pos < length)
	{
		auto c = line[pos];

		// A double quote starts a string
		if (c == '"')
		{
			// Flush the preceding default/punctuation range
			flush_range (ranges, State::Default, token_start, pos, continues_from_previous);
			continues_from_previous = false;

			state = State::String;
			token_start = pos;
			pos++; // consume the opening quote

			bool escaped = false;
			bool closed = false;

			while (pos < length)
			{
				auto sc = line[pos];
				pos++;

				if (escaped)
				{
					escaped = false;
					continue;
				}

				if (sc == '\\')
				{
					escaped = true;
					continue;
				}

				if (sc == '"')
				{
					closed = true;
					break;
				}
			}

			flush_range (ranges, State::String, token_start, pos, false);

			if (!closed)
			{
				// Unterminated string continues to the next line
				ranges.back ().continues_to_next = true;
				return ranges;
			}

			state = State::Default;
			token_start = pos;
			continue;
		}

		// A letter starts a keyword (true/false/null or any identifier)
		if (is_keyword_char (c))
		{
			flush_range (ranges, State::Default, token_start, pos, continues_from_previous);
			continues_from_previous = false;

			token_start = pos;

			while (pos < length && is_keyword_char (line[pos]))
			{
				pos++;
			}

			flush_range (ranges, State::Keyword, token_start, pos, false);
			state = State::Default;
			token_start = pos;
			continue;
		}

		// A digit or a sign may start a number
		if (std::isdigit ((unsigned char) c) || c == '-' || c == '+')
		{
			auto number_end = scan_number (line, pos, length);

			if (number_end > pos)
			{
				flush_range (ranges, State::Default, token_start, pos, continues_from_previous);
				continues_from_previous = false;

				flush_range (ranges, State::Number, pos, number_end, false);
				state = State::Default;
				token_start = number_end;
				pos = number_end;
				continue;
			}
		}

		// Punctuation or whitespace: stay in default, just advance
		pos++;
	}

	// Flush the trailing default range
	flush_range (ranges, State::Default, token_start, length, continues_from_previous);

	// The line ends in the default state: mark continuation so the next line
	// can continue it. For an empty line (or when a token ended exactly at EOL)
	// produce an explicit zero-length default range to carry the state.
	if (!ranges.empty ()
		&& ranges.back ().type == ColorRangeType::plain
		&& ranges.back ().start + ranges.back ().length == length)
	{
		ranges.back ().continues_to_next = true;
	}
	else
	{
		ColorRange range;
		range.start = length;
		range.length = 0;
		range.type = ColorRangeType::plain;
		range.color = ::Wenv::Display::Palette::Default_color;
		range.continues_from_previous = false;
		range.continues_to_next = true;
		ranges.push_back (range);
	}

	return ranges;
}

} // namespace Wenv::Apps::Colorizers
