---
name: Growtopia Lab
description: A native Windows work surface for local display names and version evidence.
colors:
  surface: "#F2F7F7"
  text: "#17262B"
  muted: "#4D6166"
  accent: "#00595C"
  warning: "#754508"
  error: "#AB1F24"
  input: "#FFFFFF"
  input-hover: "#DEF0F0"
  input-active: "#CFE8E8"
  border: "#A6BDBF"
  button: "#C9E3E3"
  button-hover: "#A3CFD1"
  button-active: "#7AB8BA"
  tab: "#DBEBEB"
  tab-selected: "#B3D9D9"
typography:
  title:
    fontFamily: "Segoe UI Semibold"
    fontSize: "27px"
  body:
    fontFamily: "Segoe UI"
    fontSize: "17px"
  evidence:
    fontFamily: "Consolas"
    fontSize: "15px"
rounded:
  window: "0px"
  control: "4px"
spacing:
  window-x: "24px"
  window-y: "20px"
  frame-x: "10px"
  frame-y: "7px"
  item-x: "12px"
  item-y: "9px"
  inner-x: "8px"
  inner-y: "6px"
components:
  button:
    backgroundColor: "{colors.button}"
    textColor: "{colors.text}"
    rounded: "{rounded.control}"
    padding: "7px 10px"
  button-hover:
    backgroundColor: "{colors.button-hover}"
  button-active:
    backgroundColor: "{colors.button-active}"
  input:
    backgroundColor: "{colors.input}"
    textColor: "{colors.text}"
    rounded: "{rounded.control}"
    padding: "7px 10px"
  tab:
    backgroundColor: "{colors.tab}"
    textColor: "{colors.text}"
    rounded: "{rounded.control}"
  tab-selected:
    backgroundColor: "{colors.tab-selected}"
  evidence:
    textColor: "{colors.text}"
    typography: "{typography.evidence}"
---

# Design System: Growtopia Lab

## Overview

Operate mode: a developer uses the app beside a game client and analysis tools at a desk. The light, cool-tinted work surface remains readable alongside Windows file dialogs and long evidence values. Standard tabs divide runtime testing from file analysis.

This is a source-derived record of the implemented native Windows interface. A user-approved conceptual seed and QUALITY BAR provenance are absent; this document does not invent or retrospectively claim either.

**Key Characteristics:**

- Light neutral surfaces with restrained teal controls.
- Native Windows typography with monospaced identity values.
- Grouped, scrollable controls and a persistent status footer.
- Evidence stays attached to the exact inputs that produced it.

## Colors

Frontmatter colors are byte-rounded hex projections of normalized RGBA values passed to ImGui. The sidecar retains the source values. ImGui's light theme supplies unspecified colors.

### Primary

Muted teal button and tab tones distinguish interaction states. Deep teal marks working status, keyboard navigation, and a connected verified test binding. A unique scan candidate also appears teal; accompanying text still requires validation.

### Neutral

Cool near-white is shared by the main window and scrolling child. White inputs have thin blue-gray outlines. Dark ink carries primary copy; muted blue-gray carries paths, instructions, and metadata. Hovered and active inputs gain a pale teal tint.

Amber marks unverified bindings, missing or ambiguous outcomes, and sections without file bytes. Red marks operation errors in the footer. Status always includes explanatory text.

## Typography

Segoe UI is the body face; Segoe UI Semibold supplies the product title. Consolas is reserved for hashes and evidence values, including current and original names. Frontmatter sizes are logical pixel inputs before monitor DPI scaling.

If Segoe UI is unavailable, the body uses ImGui's embedded face. Missing title or evidence fonts fall back to the loaded body face. Keyboard navigation is enabled; the teal ImGui navigation cursor marks the active keyboard target.

## Layout

The native resizable window starts at 1080 by 850 logical pixels, including its frame. Source enforces a minimum tracking size of 880 by 620. Sizes scale using the primary monitor's DPI at startup. Minimum-size rendering remains unverified: the retained resize attempt did not change the captured window size.

The title and one-line purpose precede Display name and Version scanner tabs. Each tab has a vertically scrolling body; a 72-pixel logical footer reservation keeps status outside that body. Section headings use separators and spacing. Wide path fields share a row with Browse; process selection shares a row with Refresh processes. The signature table has a scrolling 150-pixel logical viewport and Section, RVA, and File offset columns.

## Elevation & Depth

The application uses flat tonal layering, borders, and separators. No custom content shadows or animated elevation are defined. Windows owns the outer window frame and native file dialog appearance.

## Shapes

Root content is square. Controls, tabs, and scrollbars share the gently rounded control radius. Inputs have a one-pixel logical border. Padding and spacing use the frontmatter scale; dimensions scale with monitor DPI.

## Components

Buttons share pale teal normal, hover, and active states. Disabled actions remain visible with ImGui's disabled treatment. Standard ImGui combo boxes, fields, tabs, and tables, plus Win32 file dialogs, preserve expected operator behavior.

**The Evidence Binding Rule.** Display identity and results only for the inputs that produced them; editing current path clears identity, scan, and comparison evidence, editing pattern or section clears scan and comparison evidence, and editing previous path clears comparison evidence.

The scanner labels the identity path, SHA-256, machine, image/file sizes, and timestamp. Scan results retain path, pattern, and section. Comparisons retain both previous and current paths and fingerprints, plus the compared pattern and section. Missing, ambiguous, unchanged unique candidate, and relocated unique candidate are distinct outcomes. Candidate status never establishes a verified runtime binding.

**The Explicit Target Rule.** Runtime actions use an explicitly selected PID; name writes require a successful, supported worker response for that same PID and a valid 1-32 character printable ASCII alias.

Process selection changes invalidate worker support. Starting a runtime request invalidates support until its response arrives; a failed request does not preserve previous support. The verified fixture supports applying and restoring a local display name. Real Growtopia writes remain unavailable without a verified binding.

File inspection, scans, comparisons, process enumeration, injection, and worker requests run asynchronously. Busy operations disable body inputs and show the operation in the footer. Errors include the operation message; an empty process list explains how to start a target and refresh. A selected section without file bytes calls for a loaded-code analysis snapshot rather than presenting an empty scan as evidence.

Retained visual checks: `evidence/screenshots/scanner-corrected.png` shows the inspected snapshot path and hash; `changed-path-clears-evidence.png` shows cleared identity after a path edit; `packed-section-warning.png` shows the no-file-bytes warning; `name-restored.png` shows fixture current and original names restored to the same value. Captures do not establish real-game mutation, every interaction state, comparison result rendering, or minimum-size rendering. Failed-worker state clearing and both comparison fingerprints were checked by source inspection.

## Do's and Don'ts

- Do keep status wording beside its semantic color.
- Do preserve explicit PID selection and evidence provenance when extending controls.
- Do use the existing native type, spacing, and control state vocabulary.
- Don't present a unique byte-pattern candidate as a verified name binding.
- Don't leave results visible after their inputs change.
- Don't claim fixture evidence proves the real client's memory layout.
