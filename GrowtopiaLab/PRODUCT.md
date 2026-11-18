# Growtopia Lab

<!-- impeccable:product-schema 1 -->

## Platform

Windows x64 desktop. This is a native C++ application, not a web or mobile surface.

## Stack

C++20, Win32, Direct3D 11, and Dear ImGui v1.93.0. The user explicitly requested C++ and Dear ImGui. A separate DLL supplies the injected worker.

## Users

The operator of the local GrowServer development environment tests the installed Growtopia client and investigates compatibility after client updates.

## Product Purpose

Test a local client display-name change and preserve enough executable identity and scan evidence to investigate later client versions. The user confirmed that the requested change is the name displayed locally in the client.

## Operating Context

The operator selects a running Growtopia or laboratory fixture process, injects the explicitly selected DLL, reads worker status, then applies or restores a local display name when a verified binding is available. The version scanner reads executable files without modifying them.

## Capabilities and Constraints

- Display names are distinct from the account name stored by GrowServer.
- Byte-pattern matches are candidates; uniqueness alone does not validate a field or function.
- The GUI exposes SHA-256 executable identity, section-limited byte scanning, and previous/current section comparisons.
- The controlled fixture has an explicit ABI and supports name changes and restoration.
- A Growtopia memory binding must be established by analysis and runtime evidence before name writes can be enabled. No unobserved address is treated as valid.
- File inspection, scans, process enumeration, injection, and named-pipe requests run in a background task so the GUI remains responsive.

## Evidence on Hand

The installed Growtopia executable, the local GrowServer source, REA MCP observations retained in `evidence/`, and a controlled test fixture. Fixture behavior is a laboratory demonstration and does not establish the real client's memory layout.

## Product Principles

- Keep file identity attached to compatibility claims.
- Show missing and ambiguous matches as distinct outcomes.
- Restore the original test name explicitly.
- Select the process before injection or any runtime request.
