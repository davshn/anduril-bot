#ifndef NARSIL_BELLY_CONSOLE_H_
#define NARSIL_BELLY_CONSOLE_H_

#include <functional>
#include <string>

// The belly's USB console input. One task reads it line by line and hands each line to
// the handlers in the order they were added, until one takes it. The provisioning
// scripts use it to store secrets, so a handler must never log the lines it reads.
using BellyConsoleHandler = std::function<bool(const std::string& line)>;

// Adds a handler that returns true when the line was its command.
void AddBellyConsoleHandler(BellyConsoleHandler handler);

// Starts the reader task once; later calls do nothing.
void StartBellyConsole();

#endif  // NARSIL_BELLY_CONSOLE_H_
