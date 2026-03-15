// SPDX-License-Identifier: GPL-3.0-or-later
// Minimal command-line interface for Monkey-Moore relative search.

#include "mmoore/search_engine.hpp"
#include "mmoore/monkey_moore.hpp"
#include "mmoore/byteswap.hpp"

#include <iostream>
#include <fstream>
#include <iomanip>
#include <string>
#include <vector>
#include <atomic>
#include <cstdint>
#include <algorithm>
#include <limits>
#include <map>

using CharType = char32_t;

// Expand map like the GUI: A or a -> full A-Z or a-z block (26 consecutive values).
template<typename DataType>
static std::vector<std::pair<unsigned, char32_t>> expand_table(
   const typename MonkeyMoore<DataType>::equivalency_map& m)
{
   std::map<unsigned, char32_t> rows;
   const unsigned max_val = static_cast<unsigned>(std::numeric_limits<DataType>::max());
   for (const auto& p : m) {
      if (p.first == 'A' || p.first == 'a') {
         unsigned counter = static_cast<unsigned>(p.second);
         for (int j = 0; j < 26; j++, counter++) {
            if (counter > max_val) counter = 0;
            rows[counter] = static_cast<char32_t>(p.first + j);
         }
      } else {
         rows[static_cast<unsigned>(p.second)] = p.first;
      }
   }
   return std::vector<std::pair<unsigned, char32_t>>(rows.begin(), rows.end());
}

static std::vector<CharType> utf8_to_codepoints(const std::string& utf8) {
   std::vector<CharType> out;
   for (size_t i = 0; i < utf8.size(); ) {
      unsigned char b = static_cast<unsigned char>(utf8[i]);
      CharType cp;
      if (b < 0x80) {
         cp = b;
         i += 1;
      } else if (b < 0xe0) {
         if (i + 1 >= utf8.size()) { cp = 0xfffd; i += 1; }
         else { cp = ((b & 0x1f) << 6) | (utf8[i + 1] & 0x3f); i += 2; }
      } else if (b < 0xf0) {
         if (i + 2 >= utf8.size()) { cp = 0xfffd; i += 1; }
         else { cp = ((b & 0x0f) << 12) | ((utf8[i+1] & 0x3f) << 6) | (utf8[i+2] & 0x3f); i += 3; }
      } else {
         if (i + 3 >= utf8.size()) { cp = 0xfffd; i += 1; }
         else { cp = ((b & 0x07) << 18) | ((utf8[i+1] & 0x3f) << 12) | ((utf8[i+2] & 0x3f) << 6) | (utf8[i+3] & 0x3f); i += 4; }
      }
      out.push_back(cp);
   }
   return out;
}

static void usage(const char* prog) {
   std::cerr << "Usage: " << prog << " <file> <keyword> [options]\n"
             << "  Relative search in a binary file for the given keyword.\n\n"
             << "Options:\n"
             << "  --16-bit       Search 16-bit values (default: 8-bit)\n"
             << "  --big-endian   Use big-endian for 16-bit (default: little-endian)\n"
             << "  -o, --output F Write match offsets to file F (one per line); default: stdout\n"
             << "  -t, --table F  Write full character table (code=char, A/a expanded to A-Z/a-z) to file F\n";
}

int main(int argc, char* argv[]) {
   if (argc < 3) {
      usage(argv[0]);
      return 1;
   }

   std::string file_path = argv[1];
   std::string keyword_str = argv[2];
   bool use_16bit = false;
   bool big_endian = false;
   std::string out_path;
   std::string table_path;

   for (int i = 3; i < argc; i++) {
      std::string arg = argv[i];
      if (arg == "--16-bit") use_16bit = true;
      else if (arg == "--big-endian") big_endian = true;
      else if ((arg == "-o" || arg == "--output") && i + 1 < argc) { out_path = argv[++i]; }
      else if ((arg == "-t" || arg == "--table") && i + 1 < argc) { table_path = argv[++i]; }
   }

   std::vector<CharType> keyword = utf8_to_codepoints(keyword_str);
   if (keyword.empty()) {
      std::cerr << "Error: keyword is empty.\n";
      return 1;
   }

   mmoore::SearchConfig config;
   config.file_path = file_path;
   config.is_relative_search = true;
   config.endianness = big_endian ? mmoore::Endianness::Big : mmoore::Endianness::Little;
   config.keyword = std::move(keyword);
   config.wildcard = '*';

   std::atomic<bool> abort{false};
   auto on_progress = [](int, mmoore::SearchStep) {};

   std::ostream* out = &std::cout;
   std::ofstream out_file;
   if (!out_path.empty()) {
      out_file.open(out_path);
      if (!out_file) {
         std::cerr << "Error: cannot write to " << out_path << "\n";
         return 1;
      }
      out = &out_file;
   }

   try {
      if (use_16bit) {
         mmoore::SearchEngine<uint16_t> engine(config);
         auto results = engine.run(on_progress, abort, false);
         for (const auto& r : results)
            *out << r.offset << "\n";
         if (!table_path.empty() && !results.empty()) {
            std::ofstream tf(table_path);
            if (!tf) { std::cerr << "Error: cannot write table to " << table_path << "\n"; return 1; }
            auto rows = expand_table<uint16_t>(results[0].values_map);
            for (const auto& row : rows) {
               tf << std::hex << std::uppercase << std::setw(4) << std::setfill('0') << row.first << std::dec << "=";
               if (row.second < 128)
                  tf << static_cast<char>(row.second) << "\n";
               else
                  tf << "U+" << std::hex << row.second << std::dec << "\n";
            }
         }
      } else {
         mmoore::SearchEngine<uint8_t> engine(config);
         auto results = engine.run(on_progress, abort, false);
         for (const auto& r : results)
            *out << r.offset << "\n";
         if (!table_path.empty() && !results.empty()) {
            std::ofstream tf(table_path);
            if (!tf) { std::cerr << "Error: cannot write table to " << table_path << "\n"; return 1; }
            auto rows = expand_table<uint8_t>(results[0].values_map);
            for (const auto& row : rows) {
               tf << std::hex << std::uppercase << std::setw(2) << std::setfill('0') << row.first << std::dec << "=";
               if (row.second < 128)
                  tf << static_cast<char>(row.second) << "\n";
               else
                  tf << "U+" << std::hex << row.second << std::dec << "\n";
            }
         }
      }
   } catch (const std::exception& e) {
      std::cerr << "Error: " << e.what() << "\n";
      return 1;
   }

   return 0;
}
