// Copyright 2016 Google Inc. All Rights Reserved.
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at
//
//     http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#include "cli.h"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

#include "config_proto.h"
#include "util.h"

using std::string_view;

namespace bloaty {
namespace {

const char usage[] = R"(Bloaty McBloatface: a size profiler for binaries.

USAGE: bloaty [OPTION]... FILE... [-- BASE_FILE...]

Options:

  --csv              Output in CSV format instead of human-readable.
  --tsv              Output in TSV format instead of human-readable.
  -c FILE            Load configuration from <file>.
  -d SOURCE,SOURCE   Comma-separated list of sources to scan.
  --debug-file=FILE  Use this file for debug symbols and/or symbol table.
  --dsym=FILE        Use this dSYM file or bundle (Mach-O only).
  --source-map=ID=FILE
                     Use this source map file for the binary. The ID can be
                     the build ID (or Wasm sourceMappingURL) or the file path
                     as specified in the command line.
                     Currently only supported for Wasm.
  -C MODE            How to demangle symbols.  Possible values are:
  --demangle=MODE      --demangle=none   no demangling, print raw symbols
                       --demangle=short  demangle, but omit arg/return types
                       --demangle=full   print full demangled type
                     The default is --demangle=short.
  --disassemble=FUNCTION
                     Disassemble this function (EXPERIMENTAL)
  --domain=DOMAIN    Which domains to show.  Possible values are:
                       --domain=vm
                       --domain=file
                       --domain=both (the default)
  -n NUM             How many rows to show per level before collapsing
                     other keys into '[Other]'.  Set to '0' for unlimited.
                     Defaults to 20.
  -s SORTBY          Whether to sort by VM or File size.  Possible values
                     are:
                       -s vm
                       -s file
                       -s both (the default: sorts by max(vm, file)).
  -w                 Wide output; don't truncate long labels.
  --help             Display this message and exit.
  --list-sources     Show a list of available sources and exit.
  --version          Display version information and exit.
  --source-filter=PATTERN
                     Only show keys with names matching this pattern.

Options for debugging Bloaty:

  --debug-vmaddr=ADDR
  --debug-fileoff=OFF
                     Print extended debugging information for the given
                     VM address and/or file offset.
  --raw-map          Dump the raw VM and file maps.
  -v                 Verbose output.  Dumps warnings encountered during
                     processing and full VM/file maps at the end.
                     Add more v's (-vv, -vvv) for even more.
)";

class ArgParser {
 public:
  ArgParser(int* argc, char** argv[])
      : argc_(*argc),
        argv_(*argv, *argv + *argc),
        out_argc_(argc),
        out_argv_(argv) {
    *out_argc_ = 0;
    ConsumeAndSaveArg();  // Executable name.
  }

  bool IsDone() { return index_ == argc_; }

  string_view Arg() {
    assert(!IsDone());
    return string_view(argv_[index_]);
  }

  string_view ConsumeArg() {
    string_view ret = Arg();
    index_++;
    return ret;
  }

  void ConsumeAndSaveArg() { (*out_argv_)[(*out_argc_)++] = argv_[index_++]; }

  // Singular flag like --csv or -v.
  bool TryParseFlag(string_view flag) {
    if (Arg() == flag) {
      ConsumeArg();
      return true;
    } else {
      return false;
    }
  }

  // Option taking an argument, for example:
  //   -n 20
  //   --config=file.bloaty
  //
  // For --long-options we accept both:
  //   --long_option value
  //   --long_option=value
  bool TryParseOption(string_view flag, string_view* val) {
    assert(flag.size() > 1);
    bool is_long = flag[1] == '-';
    string_view arg = Arg();
    if (TryParseFlag(flag)) {
      if (IsDone()) {
        THROWF("option '$0' requires an argument", flag);
      }
      *val = ConsumeArg();
      return true;
    } else if (is_long && arg.starts_with(flag) && arg.size() > flag.size() &&
               arg[flag.size()] == '=') {
      *val = arg.substr(flag.size() + 1);
      index_++;
      return true;
    } else {
      return false;
    }
  }

  bool TryParseIntegerOption(string_view flag, int* val) {
    string_view val_str;
    if (!TryParseOption(flag, &val_str)) {
      return false;
    }

    if (!ParseInt(val_str, val)) {
      THROWF("option '$0' had non-integral argument: $1", flag, val_str);
    }

    return true;
  }

  bool TryParseUint64Option(string_view flag, uint64_t* val) {
    string_view val_str;
    if (!TryParseOption(flag, &val_str)) {
      return false;
    }

    try {
      *val = std::stoull(std::string(val_str), nullptr, 0);
    } catch (...) {
      THROWF("option '$0' had non-integral argument: $1", flag, val_str);
    }

    return true;
  }

 public:
  int argc_;
  std::vector<char*> argv_;
  int* out_argc_;
  char*** out_argv_;
  int index_ = 0;
};

bool DoParseOptions(bool skip_unknown, int* argc, char** argv[],
                    AnalysisOptions* options, OutputOptions* output_options) {
  bool saw_separator = false;
  ArgParser args(argc, argv);
  string_view option;
  int int_option;
  uint64_t uint64_option;
  bool has_domain = false;

  while (!args.IsDone()) {
    if (args.TryParseFlag("--")) {
      if (saw_separator) {
        THROW("'--' option should only be specified once");
      }
      saw_separator = true;
    } else if (args.TryParseFlag("--csv")) {
      output_options->output_format = OutputFormat::kCSV;
    } else if (args.TryParseFlag("--tsv")) {
      output_options->output_format = OutputFormat::kTSV;
    } else if (args.TryParseFlag("--raw-map")) {
      options->dump_raw_map = true;
    } else if (args.TryParseOption("-c", &option)) {
      MergeConfigFile(option, options);
    } else if (args.TryParseOption("-d", &option)) {
      std::vector<std::string> names = SplitString(option, ',');
      for (const auto& name : names) {
        options->data_sources.push_back(name);
      }
    } else if (args.TryParseOption("-C", &option) ||
               args.TryParseOption("--demangle", &option)) {
      if (option == "none") {
        options->demangle = DemangleMode::kNone;
      } else if (option == "short") {
        options->demangle = DemangleMode::kShort;
      } else if (option == "full") {
        options->demangle = DemangleMode::kFull;
      } else {
        THROWF("unknown value for --demangle: $0", option);
      }
    } else if (args.TryParseOption("--debug-file", &option)) {
      options->debug_filenames.push_back(std::string(option));
    } else if (args.TryParseOption("--dsym", &option)) {
      options->dsym_paths.push_back(std::string(option));
    } else if (args.TryParseUint64Option("--debug-fileoff", &uint64_option)) {
      if (options->trace.debug_fileoff.has_value()) {
        THROW("currently we only support a single debug fileoff");
      }
      options->trace.debug_fileoff = uint64_option;
    } else if (args.TryParseUint64Option("--debug-vmaddr", &uint64_option)) {
      if (options->trace.debug_vmaddr.has_value()) {
        THROW("currently we only support a single debug vmaddr");
      }
      options->trace.debug_vmaddr = uint64_option;
    } else if (args.TryParseOption("--disassemble", &option)) {
      options->disassemble_function = std::string(option);
    } else if (args.TryParseIntegerOption("-n", &int_option)) {
      if (int_option == 0) {
        options->rollup.max_rows_per_level = INT64_MAX;
      } else {
        options->rollup.max_rows_per_level = int_option;
      }
    } else if (args.TryParseOption("--domain", &option)) {
      has_domain = true;
      if (option == "vm") {
        output_options->show = ShowDomain::kShowVM;
      } else if (option == "file") {
        output_options->show = ShowDomain::kShowFile;
      } else if (option == "both") {
        output_options->show = ShowDomain::kShowBoth;
      } else {
        THROWF("unknown value for --domain: $0", option);
      }
    } else if (args.TryParseOption("-s", &option)) {
      if (option == "vm") {
        options->rollup.sort_by = SortBy::kVMSize;
      } else if (option == "file") {
        options->rollup.sort_by = SortBy::kFileSize;
      } else if (option == "both") {
        options->rollup.sort_by = SortBy::kBoth;
      } else {
        THROWF("unknown value for -s: $0", option);
      }
    } else if (args.TryParseOption("--source-filter", &option)) {
      options->rollup.source_filter = std::string(option);
    } else if (args.TryParseOption("--source-map", &option)) {
      options->source_maps.push_back(std::string(option));
    } else if (args.TryParseFlag("-v")) {
      options->trace.verbose_level = 1;
    } else if (args.TryParseFlag("-vv")) {
      options->trace.verbose_level = 2;
    } else if (args.TryParseFlag("-vvv")) {
      options->trace.verbose_level = 3;
    } else if (args.TryParseFlag("-w")) {
      output_options->max_label_len = SIZE_MAX;
    } else if (args.TryParseFlag("--list-sources")) {
      for (const auto& source : BuiltInDataSources()) {
        fprintf(stderr, "%s %s\n", FixedWidthString(source.name, 15).c_str(),
                source.description);
      }
      return false;
    } else if (args.TryParseFlag("--help")) {
      puts(usage);
      return false;
    } else if (args.TryParseFlag("--version")) {
      printf("Bloaty McBloatface 1.1\n");
      return false;
    } else if (args.Arg().starts_with("-")) {
      if (skip_unknown) {
        args.ConsumeAndSaveArg();
      } else {
        THROWF("Unknown option: $0", args.Arg());
      }
    } else {
      if (saw_separator) {
        options->base_filenames.push_back(std::string(args.ConsumeArg()));
      } else {
        options->filenames.push_back(std::string(args.ConsumeArg()));
      }
    }
  }

  // Base files can come from "--" or from a -c config file's base_filename.
  if (!options->base_filenames.empty()) {
    output_options->showAllSizesCSV = true;
  }

  if (options->data_sources.empty() &&
      !options->disassemble_function.has_value()) {
    // Default when no sources are specified.
    options->data_sources.push_back("sections");
  }

  if (has_domain && !options->rollup.sort_by.has_value()) {
    // Default to sorting by what we are showing.
    switch (output_options->show) {
      case ShowDomain::kShowFile:
        options->rollup.sort_by = SortBy::kFileSize;
        break;
      case ShowDomain::kShowVM:
        options->rollup.sort_by = SortBy::kVMSize;
        break;
      case ShowDomain::kShowBoth:
        options->rollup.sort_by = SortBy::kBoth;
        break;
    }
  }

  return true;
}

}  // namespace

bool ParseOptions(bool skip_unknown, int* argc, char** argv[],
                  AnalysisOptions* options, OutputOptions* output_options,
                  std::string* error) {
  error->clear();
  try {
    return DoParseOptions(skip_unknown, argc, argv, options, output_options);
  } catch (const bloaty::Error& e) {
    error->assign(e.what());
    return false;
  }
}

}  // namespace bloaty
