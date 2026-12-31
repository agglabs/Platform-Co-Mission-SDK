#pragma once
#include <Arduino.h>
#include <cJSON.h>

#include "PlatformStorage.h"

// Answers what Platform asks about files. Lists and names are answered at once. The files
// themselves go over HTTPS in their own task, so a long one does not stop the connection.

void platformDiskBegin(const PlatformStorage &storage);
/** Takes a message of the type "files". */
void platformDiskReceive(const cJSON *message, const String &token);
