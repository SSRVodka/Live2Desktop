/**
 * @file tools.h
 * @brief Cubism Platform Abstraction Layer.
 *
 * @author Copyright(c) Live2D Inc. && SSRVodka
 * @date   Feb 12, 2024
 */

#pragma once

#include <string>
#include <CubismFramework.hpp>

namespace ToolFunctions {
Csm::csmByte* LoadFileAsBytes(const std::string path, Csm::csmSizeInt* size);
void ReleaseBytes(Csm::csmByte* bytes);
void PrintMessage(const Csm::csmChar* message);
} // namespace ToolFunctions
