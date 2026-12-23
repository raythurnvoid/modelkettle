#pragma once
#include <string>

// The exit code of a service that ends because another one runs.
constexpr int another_service = 3;

// Finds the service of this user, or starts it, and prints its line. `program` is the full path of this program.
int connect(const std::string& program);
// The answer of the service to GET /v1/service?nonce=<nonce>.
std::string proof(const std::string& proof_key, const std::string& nonce);
