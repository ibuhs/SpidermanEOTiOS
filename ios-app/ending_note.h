// How the app ended, for endings that leave no crash report on the phone. The runtime writes its
// own crash text to stderr, which goes nowhere on iOS: here it goes to logs/ending.txt, together
// with a line for a normal exit and for signals the runtime does not report. Only in the game's
// own app; another host has its own log.
#pragma once

#import <Foundation/Foundation.h>

#include <execinfo.h>
#include <fcntl.h>
#include <signal.h>
#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace ending_note {

inline void Signal(int number) {
  const char* name = strsignal(number);
  write(STDERR_FILENO, "Ended by signal: ", 17);
  write(STDERR_FILENO, name, strlen(name));
  write(STDERR_FILENO, "\n", 1);
  void* frames[64];
  backtrace_symbols_fd(frames, backtrace(frames, 64), STDERR_FILENO);
  if (number == SIGPIPE) {
    return;  // a write to a closed connection: no reason to end the game, and iOS would not report it
  }
  signal(number, SIG_DFL);
  raise(number);
}

inline void Exit() {
  std::fputs("Ended by exit()\n", stderr);
  void* frames[64];
  backtrace_symbols_fd(frames, backtrace(frames, 64), STDERR_FILENO);
}

inline void Begin(NSString* logs) {
  if (![NSBundle.mainBundle.bundleIdentifier isEqualToString:@"org.spidermaneotrecomp.ios"]) {
    return;
  }
  [NSFileManager.defaultManager createDirectoryAtPath:logs
                          withIntermediateDirectories:YES
                                           attributes:nil
                                                error:nil];
  const int file = open([logs stringByAppendingPathComponent:@"ending.txt"].fileSystemRepresentation,
                        O_WRONLY | O_CREAT | O_APPEND, 0644);
  if (file < 0) {
    return;
  }
  dup2(file, STDERR_FILENO);
  close(file);
  std::fprintf(stderr, "\nStarted %s\n", NSDate.date.description.UTF8String);
  for (const int number : {SIGTRAP, SIGPIPE, SIGTERM, SIGSYS, SIGXCPU}) {
    signal(number, Signal);
  }
  std::atexit(Exit);
}

}  // namespace ending_note
