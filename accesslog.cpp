/*
 * Copyright (c) 2026 Martin Decky
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * - Redistributions of source code must retain the above copyright
 *   notice, this list of conditions and the following disclaimer.
 * - Redistributions in binary form must reproduce the above copyright
 *   notice, this list of conditions and the following disclaimer in the
 *   documentation and/or other materials provided with the distribution.
 * - The name of the author may not be used to endorse or promote products
 *   derived from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR
 * IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES
 * OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED.
 * IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
 * DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
 * THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include <unistd.h>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <iostream>
#include <vector>
#include <string>
#include <string_view>
#include <ranges>
#include <regex>
#include <format>

/** Parts of a string */
using string_parts = std::vector<std::string>;

/** Date/time representation */
typedef struct {
	unsigned long int year;
	unsigned long int month;
	unsigned long int day;

	unsigned long int hour;
	unsigned long int minute;
	unsigned long int second;

	long int offset;
} datetime;

/** Basic prefix of the domain directories */
static const std::string prefix = "/home/httpd";

/** Date/time regular expression
 *
 * The format is [DD-Mon-YYYY:HH:MM:SS +off]
 *
 */
static const std::regex
    datetime_regex("\\[(..)/(...)/(....):(..):(..):(..) (.....)\\]");

/** Command-line argument filter */
static const std::regex arg_filter("[a-z]*");

/** Basic suffix for the domain directories */
static std::string suffix = "";

/** Decode unsigned integer from string (base 10)
 *
 * @param decimal String to decode.
 *
 * @throw std::invalid_argument Invalid numerical string.
 *
 * @return Decoded integer.
 *
 */
static unsigned long int dec_decode(const std::string &decimal)
{
	char *err;
	auto val = strtoul(decimal.c_str(), &err, 10);
	if ((err == nullptr) || (*err != '\0')) [[unlikely]]
		throw std::invalid_argument(std::format("'{}' is not integer",
		    decimal));

	return val;
}

/** Decode signed integer from string (base 10)
 *
 * @param decimal String to decode.
 *
 * @throw std::invalid_argument Invalid numerical string.
 *
 * @return Decoded integer.
 *
 */
static long int dec_decode_signed(const std::string &decimal)
{
	char *err;
	auto val = strtol(decimal.c_str(), &err, 10);
	if ((err == nullptr) || (*err != '\0')) [[unlikely]]
		throw std::invalid_argument(std::format("'{}' is not integer",
		    decimal));

	return val;
}

/** Decode month number from abbreviation
 *
 * @param month Month abbreviation.
 *
 * @throw std::invalid_argument Invalid month abbreviation.
 *
 * @return Month number (1-based).
 *
 */
static unsigned long int month_decode(const std::string &month)
{
	if (month == "Jan")
		return 1;

	if (month == "Feb")
		return 2;

	if (month == "Mar")
		return 3;

	if (month == "Apr")
		return 4;

	if (month == "May")
		return 5;

	if (month == "Jun")
		return 6;

	if (month == "Jul")
		return 7;

	if (month == "Aug")
		return 8;

	if (month == "Sep")
		return 9;

	if (month == "Oct")
		return 10;

	if (month == "Nov")
		return 11;

	if (month == "Dec")
		return 12;

	throw std::invalid_argument(std::format("'{}' is not a month", month));
}

/** Split string into parts
 *
 * @param str   String to tokenize.
 * @param delim Delimiter between tokens.
 *
 * @return Tokenized string.
 *
 */
static string_parts string_split(const std::string_view str, const char delim)
{
	return str | std::views::split(delim) | std::ranges::to<string_parts>();
}

/** Extract date/time from log entry
 *
 * @param entry Log entry.
 *
 * @throw std::invalid_argument Invalid or no date/time signature.
 *
 * @return Decoded date/time.
 *
 */
static datetime extract_datetime(const std::string &entry)
{
	datetime res;

	std::smatch match;
	if (std::regex_search(entry, match, datetime_regex)) {
		if (match.size() != 8) [[unlikely]]
			throw std::invalid_argument("Invalid date/time format");

		res.day = dec_decode(match[1]);
		res.month = month_decode(match[2]);
		res.year = dec_decode(match[3]);

		res.hour = dec_decode(match[4]);
		res.minute = dec_decode(match[5]);
		res.second = dec_decode(match[6]);

		res.offset = dec_decode_signed(match[7]);
	} else [[unlikely]]
		std::invalid_argument("Date/time not found");

	return res;
}

/** Long write (wrapper for write(2))
 *
 * @param fd   File descriptor.
 * @param buf  Data to write.
 * @param size Number of bytes to write.
 *
 */
static void write_long(int fd, const char *buf, size_t size)
{
	size_t total = 0;
	size_t remainder = size;

	while (total < size) {
		ssize_t written = write(fd, buf, remainder);
		if (written < 0) [[unlikely]]
			return;

		buf += written;
		total += written;
		remainder -= written;
	}
}

/** Process log entry and store to domain log
 *
 * @param entry Log entry to process.
 *
 */
static void process_entry(const std::string &entry)
{
	/* Ignore leading spaces */
	auto domain_start = entry.find_first_not_of(' ');
	if (domain_start == std::string::npos) [[unlikely]]
		throw std::invalid_argument("Empty entry");

	/* Find domain name end */
	auto domain_end = entry.find_first_of(' ', domain_start);

	if (domain_end == std::string::npos) [[unlikely]]
		throw std::invalid_argument("No data");

	if (domain_start >= domain_end) [[unlikely]]
		throw std::invalid_argument("Invalid domain");

	/* Ignore leading spaces in log entry */
	auto entry_start = entry.find_first_not_of(' ', domain_end);
	if (entry_start == std::string::npos) [[unlikely]]
		throw std::invalid_argument("Invalid data");

	/* Split domain into components */
	auto domain = entry.subview(domain_start, domain_end - domain_start);
	auto domain_parts = string_split(domain, '.');

	/* Ignore domains with a single component (typically an IPv6 address) */
	if (domain_parts.size() < 2) [[unlikely]]
		return;

	/* Extract date/time */
	auto data = entry.substr(entry_start);
	auto datetime = extract_datetime(data);

	/*
	 * Domain log path is
	 * ${PREFIX}/${2ND_LEVEL_DOMAIN}/logs/${YYYY}-${MM}${SUFFIX}
	 */
	auto log_path = std::format("{}/{}.{}/logs/{:04}-{:02}{}", prefix,
	    domain_parts[domain_parts.size() - 2],
	    domain_parts[domain_parts.size() - 1],
	    datetime.year, datetime.month, suffix);
	auto log_file = std::format("{}/{}", log_path, domain);

	/* Make sure the paths exists, ignore errors */
	mkdir(log_path.c_str(), S_IRUSR | S_IWUSR | S_IXUSR | S_IRGRP | S_IXGRP |
	    S_IROTH | S_IXOTH);

	/* Open domain log for appending, ignore errors */
	auto fd = open(log_file.c_str(), O_WRONLY | O_CREAT | O_APPEND |
	    O_LARGEFILE, S_IRUSR | S_IWUSR | S_IRGRP | S_IROTH);
	if (fd < 0) [[unlikely]]
		return;

	/* Store log entry, ignore errors */
	write_long(fd, data.data(), data.length());
	write_long(fd, "\n", 1);
	close(fd);
}

int main(int argc, char *argv[])
{
	/* Get optional suffix */
	if (argc > 1) {
		std::string arg = argv[1];
		std::smatch match;
		if (std::regex_search(arg, match, arg_filter))
			suffix = std::format(".{}", match[0].str());
	}

	/* Process each line of input */
	std::string entry;
	while (std::getline(std::cin, entry, '\n')) {
		/* All exceptions are treated non-fatal */
		try {
			process_entry(entry);
		} catch (std::exception &e) {
			std::cerr << "Exception processing access log entry: " <<
			    e.what() << std::endl;
		} catch (...) {
			std::cerr << "Unexpected exception while processing access log "
			    "entry" << std::endl;
		}
	}

	return 0;
}
