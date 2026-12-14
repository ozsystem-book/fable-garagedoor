// =============================================================================
// serial_cli.h
//   CLI command system - {cmd, func, help} struct-array pattern
//   - command input is Web Console only (POST /api/cli)
//   - output is abstracted as a Print& argument → Web response / internal buffer or anything else
//
//   [Why Serial is not used]
//     homeSpan.poll() polls Serial directly and handles single-character commands.
//     If our CLI read()s the same stream, each steals the other's characters and both break.
//     So Serial = HomeSpan only, CLI = Web Console only.
//     Cli::handleSerial() is a no-op kept for interface compatibility.
//
//   [Execution flow]
//     1) the Web Console receives the command string via POST /api/cli
//     2) parseAndDispatch() is called
//     3) tokenise the command → search CLI_TABLE → call the matching function
//
//   Book mapping:
//     - Ch 13: CLI Commands (Web Console only)
//     - Appendix I: HomeSpan's hold on Serial and the division of roles
// =============================================================================
#pragma once

#include <Arduino.h>

// CLI command function signature
//   argc: number of arguments (argv[0] is the command itself)
//   argv: argument array (not NULL terminated; use argc)
//   out:  output stream (Serial or the Web response)
//   return value: 0=success, negative=error (a code meaningful to the caller)
typedef int (*CliFunc)(int argc, const char** argv, Print& out);

struct CliCommand {
  const char* cmd;
  CliFunc     func;
  const char* help;
};

class Cli {
public:
  // initialisation
  static void begin();

  // no-op (Serial is HomeSpan only). Kept for interface compatibility.
  static void handleSerial();

  // Parse and run a command line (also called from the Web Console)
  // line: command string without a newline
  static int parseAndDispatch(const char* line, Print& out);

  // Run a command directly (for tests/internal use)
  static int dispatch(int argc, const char** argv, Print& out);

  // Public - used by the help command to walk the table
  static const CliCommand* table();
  static size_t tableSize();
};
