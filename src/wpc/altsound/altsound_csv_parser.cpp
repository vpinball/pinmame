// ---------------------------------------------------------------------------
// altsound_csv_parser.cpp
//
// Parser for legacy and traditional altsound format CSV files
// ---------------------------------------------------------------------------
// license:BSD-3-Clause
// copyright-holders:Carsten Wächter, Dave Roscoe
// ---------------------------------------------------------------------------
#include "altsound_csv_parser.hpp"

#include <cctype>
#include <iomanip>
#include <algorithm>

#include "altsound_logger.hpp"

extern AltsoundLogger alog;

using std::string;

// ----------------------------------------------------------------------------
// CTOR/DTOR
// ----------------------------------------------------------------------------

AltsoundCsvParser::AltsoundCsvParser(const std::string& altsound_path_in)
: altsound_path(altsound_path_in)
{
	filename = altsound_path + "/altsound.csv";
}

// ----------------------------------------------------------------------------

// A comment line: '#' as its first character after any blanks and quotes, so that a sample can
// be turned off without deleting its line
static bool is_comment_line(const std::string& line)
{
	const size_t pos = line.find_first_not_of(" \t\"");
	return pos != std::string::npos && line[pos] == '#';
}

// The header row: its first field is ID, also if a tool wrote it as a comment ("#ID,...")
static bool is_header_line(const std::string& line)
{
	const size_t pos = line.find_first_not_of(" \t\"#");
	return pos != std::string::npos && line.size() >= pos + 2 &&
		(line[pos] == 'I' || line[pos] == 'i') && (line[pos + 1] == 'D' || line[pos + 1] == 'd');
}

static bool is_blank_line(const std::string& line)
{
	return line.find_first_not_of(" \t") == std::string::npos;
}

bool AltsoundCsvParser::parse(std::vector<AltsoundSampleInfo>& samples_out)
{
	ALT_DEBUG(0, "BEGIN AltsoundCsvParser::parse()");
	INDENT;

	std::ifstream file(filename);
	if (!file.is_open()) {
		ALT_ERROR(0, "Unable to open file: %s", filename.c_str());

		OUTDENT;
		ALT_DEBUG(0, "END AltsoundCsvParser::parse()");
		return false;
	}

	std::string line;

	// the header row, after any blank or comment lines above it
	while (std::getline(file, line)) {
		if (!line.empty() && line.back() == '\r')
			line.pop_back();
		if (!is_blank_line(line) && (!is_comment_line(line) || is_header_line(line)))
			break;
	}

	// the first eight columns are taken by position, as always. Optional columns after FNAME are
	// found by their header name (see README), so older versions, which stop reading after FNAME,
	// still load the pack
	const std::vector<string> columns = parseHeader(line);

	bool success = true;

	try {
		while (std::getline(file, line)) {
			// a CSV with Windows line ends read where they are not converted
			if (!line.empty() && line.back() == '\r')
				line.pop_back();

			if (is_blank_line(line) || is_comment_line(line))
				continue;

			// Some Altsounds use quotes around fields.  These need to be removed.
			line.erase(std::remove(line.begin(), line.end(), '\"'), line.end());

			std::stringstream ss(line);
			std::string field;
			AltsoundSampleInfo entry;

			// Assume the fields are in the following order:
			// ID, CHANNEL, DUCK, GAIN, LOOP, STOP, NAME, FNAME

			// ID
			if (std::getline(ss, field, ',')) {
				entry.id = std::stoul(trim(field), nullptr, 16);
			}
			else {
				ALT_ERROR(0, "Failed to parse sample ID value");
				success = false;
				entry.id = 0;  // assign some default value
				break;
			}

			// CHANNEL
			if (std::getline(ss, field, ',')) {
				std::string trimmed = trim(field);

				if (trimmed.empty()) {
					entry.channel = -1;
				}
				else {
					int val = std::stoi(trimmed);
					if (val == 0 || val == 1 || val == -1) {
						entry.channel = val;
					}
					else {
						ALT_WARNING(1, "Invalid sample CHANNEL value: %d", val);
						entry.channel = -1;  // assign some default value
					}
				}
			}
			else {
				ALT_ERROR(0, "Failed to parse sample CHANNEL value");
				success = false;
				entry.channel = -1;  // assign some default value
				break;
			}

			// DUCK
			if (std::getline(ss, field, ',')) {
				float val = std::stof(trim(field));
				entry.ducking = entry.channel == 0 ? 100.0f : val < 0.0f ? -1.0f : val > 100.0f ? 1.0f : val / 100.0f;
			}
			else {
				ALT_ERROR(0, "Failed to parse sample DUCK value");
				success = false;
				entry.ducking = 0.0f;  // assign some default value
				break;
			}

			// GAIN
			if (std::getline(ss, field, ',')) {
				float val = std::stof(trim(field));
				entry.gain = val < 0.0f ? 0.0f : val > 100.0f ? 1.0f : val / 100.0f;
			}
			else {
				ALT_ERROR(0, "Failed to parse sample GAIN value");
				success = false;
				entry.gain = 0.0f;  // assign some default value
				break;
			}

			// LOOP
			if (std::getline(ss, field, ',')) {
				entry.loop = std::stoul(trim(field)) == 100;
			}
			else {
				ALT_ERROR(0, "Failed to parse sample LOOP value");
				success = false;
				entry.loop = false;  // assign some default value
				break;
			}

			// STOP
			if (std::getline(ss, field, ',')) {
				entry.stop = std::stoul(trim(field)) == 1;
			}
			else {
				ALT_ERROR(0, "Failed to parse sample STOP value");
				success = false;
				entry.stop = false;  // assign some default value
				break;
			}

			// NAME
			if (std::getline(ss, field, ',')) {
				entry.name = toLowerCase(trim(field));
			}
			else {
				success = false;
				entry.name.clear();  // assign some default value
			}

			// FNAME: empty or "-" is a control row, which plays nothing (see STOPS)
			if (std::getline(ss, field, ',')) {
				field = trim(field);
			}
			else {
				field.clear(); // the line ends after NAME (or with an empty FNAME)
			}

			if (field.empty() || field == "-") {
				entry.fname.clear();
			}
			else {
				std::replace(field.begin(), field.end(), '\\', '/');
				entry.fname = altsound_path + '/' + field;
			}

			// optional columns, by header name
			for (size_t col = 8; std::getline(ss, field, ','); ++col) {
				if (col < columns.size()) {
					// an invalid optional value is ignored, not a reason to reject the pack
					try {
						parseOptionalField(columns[col], trim(field), entry);
					}
					catch (const std::exception&) {
						ALT_WARNING(0, "Sample ID 0x%04X: invalid %s value: %s", entry.id, columns[col].c_str(), trim(field).c_str());
					}
				}
			}

			if (entry.loop_end != 0 && entry.loop_end <= entry.loop_start) {
				ALT_WARNING(0, "Sample ID 0x%04X: LOOP_END must come after LOOP_START, loop points ignored", entry.id);
				entry.loop_start = entry.loop_end = 0;
			}

			if (entry.fname.empty() && !entry.stop && !entry.stops.any()) {
				ALT_WARNING(0, "Sample ID 0x%04X has no sample and stops nothing", entry.id);
			}

			samples_out.emplace_back(entry);

			std::ostringstream debug_stream;
			debug_stream << "ID = 0x" << std::setfill('0') << std::setw(4) << std::hex << entry.id << std::dec
						 << ", CHANNEL = " << entry.channel
						 << ", DUCKING = " << std::fixed << std::setprecision(2) << entry.ducking
						 << ", GAIN = " << std::fixed << std::setprecision(2) << entry.gain
						 << ", LOOP = " << entry.loop
						 << ", GROUP = " << entry.group
						 << ", LOOP_START = " << entry.loop_start
						 << ", LOOP_END = " << entry.loop_end
						 << ", NAME = " << entry.name
						 << ", FNAME = " << entry.fname;

			ALT_DEBUG(0, debug_stream.str().c_str());
		}
	}
	catch (std::exception& e) { // catch by reference
		ALT_ERROR(0, "AltsoundCsvParser::parse(): %s", e.what());
		success = false;
	}

	OUTDENT;
	ALT_DEBUG(0, "END AltsoundCsvParser::parse()");
	return success;
}

// ----------------------------------------------------------------------------

std::vector<string> AltsoundCsvParser::parseHeader(string line)
{
	if (!line.empty() && line.back() == '\r')
		line.pop_back();
	line.erase(std::remove(line.begin(), line.end(), '\"'), line.end());

	std::vector<string> columns;
	std::stringstream ss(line);
	string field;
	while (std::getline(ss, field, ',')) {
		field = trim(field);
		std::transform(field.begin(), field.end(), field.begin(), ::toupper);
		columns.push_back(field);
	}
	return columns;
}

// ----------------------------------------------------------------------------

void AltsoundCsvParser::parseOptionalField(const string& column, const string& value, AltsoundSampleInfo& entry)
{
	if (value.empty())
		return; // default

	if (column == "GROUP") {
		// exclusive group: a new sample of the group stops the one that plays, as a DCS sound board
		// channel does. Music (0) and jingle (1) are exclusive anyway
		const int group = std::stoi(value);
		if (group < 0) {
			ALT_WARNING(1, "Invalid GROUP value: %s", value.c_str());
		}
		else if (entry.channel != -1) {
			ALT_WARNING(1, "GROUP is only used for CHANNEL -1, ignored for ID 0x%04X", entry.id);
		}
		else {
			entry.group = group;
		}
	}
	else if (column == "STOPS") {
		// music, jingle, sfx, all and group numbers, separated by '|' or blanks
		string tokens = value;
		std::replace(tokens.begin(), tokens.end(), '|', ' ');
		std::stringstream ts(tokens);
		string token;
		while (ts >> token) {
			token = toLowerCase(token);
			if (token == "music") {
				entry.stops.music = true;
			}
			else if (token == "jingle") {
				entry.stops.jingle = true;
			}
			else if (token == "sfx") {
				entry.stops.sfx = true;
			}
			else if (token == "all") {
				entry.stops.music = entry.stops.jingle = entry.stops.sfx = true;
			}
			else if (std::all_of(token.begin(), token.end(), ::isdigit)) {
				entry.stops.groups.push_back(std::stoi(token));
			}
			else {
				ALT_WARNING(1, "Unknown STOPS value: %s", token.c_str());
			}
		}
	}
	else if (column == "LOOP_START" || column == "LOOP_END") {
		// in frames of the sample file, so a loop can be cut sample-exact (an intro plays once, then
		// the body repeats). Only used for looping samples (LOOP = 100)
		const unsigned long long frame = std::stoull(value);
		if (column == "LOOP_START")
			entry.loop_start = frame;
		else
			entry.loop_end = frame;
	}
	else if (column == "DUCKS") {
		// music and/or jingle, separated by '|' or blanks
		string tokens = value;
		std::replace(tokens.begin(), tokens.end(), '|', ' ');
		std::stringstream ts(tokens);
		string token;
		entry.ducks_music = entry.ducks_jingle = false;
		while (ts >> token) {
			token = toLowerCase(token);
			if (token == "music")
				entry.ducks_music = true;
			else if (token == "jingle")
				entry.ducks_jingle = true;
			else
				ALT_WARNING(1, "Unknown DUCKS value: %s", token.c_str());
		}
	}
	else if (column == "DUCK_ATTACK") {
		entry.duck_attack_ms = static_cast<unsigned int>(std::stoul(value));
	}
	else if (column == "DUCK_RELEASE") {
		entry.duck_release_ms = static_cast<unsigned int>(std::stoul(value));
		entry.duck_release_set = true;
	}
	else if (column == "DUCK_HOLD") {
		entry.duck_hold_ms = static_cast<unsigned int>(std::stoul(value));
	}
	else {
		ALT_DEBUG(1, "Ignoring unknown column: %s", column.c_str());
	}
}
