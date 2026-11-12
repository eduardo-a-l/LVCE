# LVCE — Live Voice Coding Environment

**Official Project Specification**  
**Version:** 1.0  
**Last reviewed:** November 12, 2026  
**Document status:** Official project vision, architecture specification, and development roadmap

---

# Part I — General Project Description

## 1. Project Overview

**LVCE (Live Voice Coding Environment)** is a free, code-driven desktop environment for virtual vocal composition, musical programming, and live coding.

The project aims to combine the expressive possibilities of a programming language with the musical control of a traditional vocal synthesis editor. Instead of relying exclusively on manual editing through graphical interfaces, users will be able to describe vocal performances through code, compose and manipulate musical structures programmatically, and work with compatible voicebanks and synthesis engines.

LVCE will integrate a dedicated musical programming language, voicebank management, phonemization, vocal synthesis, an audio engine, a real-time playback scheduler, and a collection of synchronized visual editors.

Code and visual editing are intended to be complementary ways of interacting with the same underlying project. Users should be able to write musical structures in code, inspect and refine them visually, and continue working in either environment without losing their work or the relationships between the different representations.

The initial compatibility focus will be on UTAU-compatible voicebanks and synthesis workflows. However, LVCE's architecture will not be fundamentally restricted to UTAU. It should allow additional voicebank formats, phonemizers, synthesis backends, and audio technologies to be incorporated as the project evolves.

LVCE is intended to become a complete and extensible vocal composition environment rather than a simple scripting interface for an existing editor.

## 2. Vision and Objectives

The central objective of LVCE is to make vocal composition more programmable, flexible, and expressive while retaining the precision and accessibility of visual musical tools.

The project is guided by the following principles.

### 2.1 Code-first musical creation

Programming should be a first-class method of composing and editing vocal performances.

Users should be able to describe notes, rhythms, lyrics, phonemes, expressions, automation, and reusable musical structures directly through a dedicated language.

The language should encourage abstraction and reuse. Repeated musical patterns, structured phrases, and complex vocal arrangements should be expressible without requiring every individual event to be entered manually.

### 2.2 Visual and code-based editing

The application should provide visual representations of the same musical information that can be expressed through code.

The Piano Roll, Timeline, Phoneme Editor, and Automation Editor should be integrated into the project model rather than functioning as disconnected tools.

Visual editors should be useful for both inspecting generated material and making precise adjustments.

### 2.3 Live coding and responsive feedback

Users should be able to modify code during a composition session and hear the resulting changes without restarting the entire project.

LVCE should support incremental evaluation, selective re-rendering, and continuous playback wherever practical.

Live coding must be designed around the limitations of audio processing and synthesis. Code evaluation and vocal synthesis should happen outside the real-time audio callback, with prepared audio being delivered to the playback system.

### 2.4 Compatibility and extensibility

UTAU-compatible voicebanks and rendering workflows are the initial compatibility priority.

However, voicebank formats, phonemization systems, and synthesis engines should be separated through clear interfaces. Supporting a new synthesis backend should not require rewriting the musical language or the entire application.

### 2.5 Local-first and accessible development

LVCE should be developed using free and appropriately licensed technologies.

The application should operate locally and should not require paid APIs, subscriptions, cloud infrastructure, or online services for its core functionality.

External services may be considered in the future only when they provide a meaningful optional benefit and do not compromise the project's accessibility or independence.

### 2.6 Non-destructive editing

The application should preserve the distinction between a user's original code, generated musical material, and manual visual adjustments.

Edits made through one interface should not unexpectedly destroy information or abstractions from another interface.

### 2.7 Reliability and musical precision

Musical timing, phoneme timing, synthesis preparation, and audio playback must be modeled separately.

The project should prioritize accurate timing, predictable rendering, safe playback, and reliable project persistence over superficial real-time responsiveness.

---

## 3. Main Features and Capabilities

### 3.1 Musical Programming Language

LVCE will include a dedicated, typed, domain-specific programming language for describing vocal performances and musical arrangements.

The language should allow users to express musical information through a textual representation that is readable, structured, and suitable for both simple compositions and more advanced procedural generation.

Planned language capabilities include:

- Musical notes, pitches, durations, rests, and rhythmic structures.
- Tracks, parts, sections, and reusable musical patterns.
- Lyrics, phonemes, and phonetic hints.
- Tempo and time-signature definitions.
- Vocal expressions and automation.
- Variables, constants, and expressions.
- Functions and reusable procedures.
- Loops and conditional structures.
- Reusable and parameterized musical patterns.
- Typed musical constructs and semantic validation.
- Integration with the project's musical model.
- Live evaluation and incremental updates.

The language should eventually support advanced programming concepts such as generics, type inference, modules, enums, pattern matching, and other abstractions that improve expressiveness and code reuse.

The language should remain focused on musical composition. User code will be evaluated and translated into musical structures outside the real-time audio callback; arbitrary user code will never execute directly inside the playback callback.

### 3.2 Voicebank Management

LVCE will include a voicebank management system initially focused on UTAU-compatible voicebanks.

The manager should be responsible for discovering, loading, inspecting, validating, and organizing voicebanks.

Planned functionality includes:

- Voicebank registration and selection.
- Voicebank metadata parsing.
- Sample and phoneme alias indexing.
- `oto.ini` parsing.
- `character.txt` parsing.
- `prefix.map` support.
- Subbank and alias management.
- OTO timing and configuration management.
- Voicebank validation and diagnostics.
- Sample file resolution.
- Voicebank-specific settings.
- Support for locally installed voicebanks.
- A structure that allows additional voicebank formats in the future.

The system must handle differences between voicebanks rather than assuming that all banks use identical conventions.

Voicebanks should normally remain external user-managed resources. LVCE must not redistribute third-party voicebanks unless their licenses explicitly permit it.

### 3.3 Phonemization System

LVCE will include a phonemization subsystem responsible for converting lyrics and language-specific input into phonemes that can be resolved against a voicebank.

The system should support different phonemization strategies depending on the voicebank format, language, and synthesis backend.

Planned capabilities include:

- Lyric-to-phoneme conversion.
- Language-specific phonemization.
- Alias resolution.
- Phonetic hints and manual phoneme overrides.
- Dictionary-based pronunciation.
- Voicebank-specific pronunciation resources.
- Multiple phonemization strategies.
- Phoneme timing and alignment.
- Manual correction of generated phonemes.
- Integration with the visual Phoneme Editor.

The architecture should allow phonemizers to be added or replaced without modifying the core musical model.

Automatic phonemization should not be assumed to work identically with every voicebank. Unsupported languages, unusual alias systems, and voicebank-specific conventions must be handled through explicit compatibility information and manual correction tools.

### 3.4 Vocal Synthesis System

LVCE will provide an extensible vocal synthesis architecture.

The initial goal is compatibility with UTAU-style sample-based synthesis workflows, including external resamplers and wavtools where supported.

The synthesis architecture should eventually accommodate:

- Traditional UTAU-compatible rendering workflows.
- External resamplers.
- External wavtools.
- Integrated renderers that perform multiple synthesis stages.
- Native or embedded synthesis implementations.
- Additional synthesis technologies in the future.

The system should abstract synthesis details from the programming language and visual editors.

A project should describe musical intent independently of the particular engine used to render it. Backend-specific features should be exposed through capability information and explicit configuration rather than being assumed to exist universally.

### 3.5 Audio Processing and Mixing

LVCE will include an audio processing system for combining and controlling rendered vocal material.

Planned functionality includes:

- Audio playback and monitoring.
- Multi-track mixing.
- Track volume and pan.
- Basic audio routing.
- Vocal expression and automation playback.
- Audio effects.
- Output-device management.
- Sample-rate and buffer configuration.
- Audio export.
- Waveform visualization.
- Future expansion into more advanced audio processing.

The audio system should be independent of the graphical interface and should not depend on a particular synthesis backend.

### 3.6 Live Coding Environment

Live coding is a central feature of LVCE.

Users should be able to modify code while a composition is open and have the application evaluate those changes, update the musical representation, and render affected material.

The live coding environment should include:

- Continuous or manually triggered code evaluation.
- Syntax highlighting and diagnostics.
- Immediate semantic feedback.
- Incremental project updates.
- Selective re-rendering.
- Render-status feedback.
- Playback continuity.
- Safe application of updated musical states.
- Clear handling of changes that cannot be rendered before their scheduled playback time.

The experience should minimize unnecessary interruptions while remaining predictable.

LVCE must not promise zero-latency synthesis. Vocal synthesis may require substantial preparation, particularly when using external rendering tools. The application should therefore prepare audio ahead of playback and apply changes as soon as the required material is available.

### 3.7 Visual Editing Environment

LVCE will provide visual editors synchronized with its programming language and musical model.

The visual environment should include:

**Code Editor**
- Editing of LVCE source files.
- Syntax highlighting.
- Diagnostics and error navigation.
- Code completion where supported.
- Navigation between declarations and musical structures.
- Integration with live evaluation.

**Piano Roll**
- Visual note arrangement.
- Pitch and duration editing.
- Note selection and manipulation.
- Musical grid and snapping.
- Expression visualization.
- Integration with generated and manually authored notes.

**Timeline and Arrangement Editor**
- Track and section organization.
- Musical part placement.
- Arrangement visualization.
- Tempo and time-signature changes.
- Navigation through the composition.

**Phoneme Editor**
- Phoneme visualization.
- Phoneme selection and correction.
- Timing adjustments.
- Alias inspection.
- Voicebank sample selection information.
- Preutterance and overlap visualization.

**Automation Editor**
- Expression curves.
- Parameter automation.
- Point and curve manipulation.
- Track-level and note-level automation.
- Visualization of supported synthesis parameters.

**Mixer and Audio Controls**
- Track volume and pan.
- Playback and monitoring controls.
- Audio-device configuration.
- Effects and routing controls.

**Waveform and Sample Visualization**
- Audio waveform display.
- Sample inspection where appropriate.
- Rendered clip visualization.
- Navigation between musical events and their corresponding audio.

The visual environment should remain modular so that additional editors and panels can be incorporated in the future.

### 3.8 Project Management and Interoperability

LVCE will have its own native project format.

The native format should preserve the complete LVCE project, including source code, project configuration, musical structures, visual overrides, and references to external resources.

Planned import and export capabilities include:

- Native LVCE project files.
- USTX import and export.
- MIDI export.
- WAV export.
- Potential additional audio formats.
- Future support for other musical or vocal synthesis project formats.

Compatibility should be based on actual format support and validation. Importing or exporting a format must not be described as fully compatible merely because some of its data can be read or written.

---

## 4. High-Level System Architecture

LVCE should be organized into independent but connected subsystems.

The general processing flow is:

```text
                  LVCE Source Code
                         |
                         v
                Lexer and Parser
                         |
                         v
                   AST / Syntax
                         |
                         v
                Semantic Analysis
                         |
                         v
               Musical Intermediate
                 Representation
                         |
             +-----------+-----------+
             |                       |
             v                       v
       Visual Editors          Phonemization
             |                       |
             |                       v
             |                Voicebank Resolution
             |                       |
             |                       v
             |                Render Planning
             |                       |
             |                       v
             |                Synthesis Backends
             |                       |
             |                       v
             |                Rendered Audio Cache
             |                       |
             +-----------+-----------+
                         |
                         v
                Transport and Scheduler
                         |
                         v
                 Audio Engine / Mixer
                         |
                         v
                    Audio Output
```

This diagram represents the conceptual architecture, not a strict execution sequence for every operation. Some stages may be evaluated independently or incrementally.

The main architectural rule is that the programming language, musical model, visual editors, voicebank system, synthesis system, and audio playback engine must communicate through well-defined interfaces.

No subsystem should require direct knowledge of the internal implementation of every other subsystem.

---

## 5. Code and Visual Editor Synchronization

Bidirectional synchronization between code and visual editors is one of LVCE's most important architectural requirements.

However, source code does not always map directly to independent musical events.

For example, a loop may generate several notes from one source statement. Editing one generated note does not necessarily imply that the original loop should be rewritten or that every generated note should change.

LVCE must therefore distinguish between authored source structures and the musical events produced by evaluating them.

### 5.1 Source Mapping and Provenance

Generated musical elements should retain information about their origin.

The musical representation should be able to identify:

- The source file.
- The relevant source-code location.
- The originating syntax node.
- The function, pattern, or loop responsible for generating the element.
- The relevant evaluation context.
- The relationship between the generated event and its source.

This information will allow visual editors to identify where generated material came from and help users understand the relationship between code and displayed elements.

### 5.2 Stable Event Identity

Generated musical elements should have persistent identities wherever possible.

Identity must not depend exclusively on their current position in a list or their generated index. Reordering or inserting events should not automatically transfer a visual adjustment to an unrelated event.

The system should use source identity, generation context, and persistent identity records to reconcile events across code updates.

Explicit identifiers may be provided for constructs where long-term identity is particularly important.

However, stability cannot be guaranteed across arbitrary source transformations. When an identity relationship becomes ambiguous, LVCE should report the situation instead of silently attaching an edit to the wrong event.

### 5.3 Non-Destructive Override Layer

Manual visual changes to procedurally generated material should be stored separately from the original source code.

For example, changing the pitch or timing of one generated note should create an override associated with that event rather than unexpectedly modifying the loop that produced it.

Overrides should be:

- Stored in the native project.
- Associated with stable event identities.
- Applied after the relevant source code has been evaluated.
- Preserved across compatible project updates.
- Visible and manageable through the interface.

The initial design should keep overrides in the project model or Musical Intermediate Representation. A dedicated override syntax in the programming language should not be introduced until a clear need has been demonstrated.

### 5.4 Materialization

Users should be able to convert generated material into explicitly authored musical events.

This operation, referred to as *materialization* or *baking*, should allow users to remove the dependency on a procedural source structure when they want independent visual editing.

The original source relationship should be preserved through undo history or project metadata where practical.

### 5.5 Editing Policies

Different forms of musical material require different editing policies.

| Material type | Expected editing behavior |
|---|---|
| Explicitly authored notes | Direct visual and code editing |
| Declarative musical structures | Direct editing when the mapping is unambiguous |
| Procedurally generated notes | Non-destructive per-instance overrides |
| Complex generated sections | Materialization when independent editing is required |
| Ambiguous source relationships | Warning and explicit user resolution |

The objective is not to make every possible visual edit automatically transform into an equivalent source-code change. The objective is to preserve meaning, prevent destructive behavior, and provide clear control over both representations.

---

## 6. Synthesis and Live Rendering Philosophy

LVCE must distinguish three concepts:

1. Musical composition and event generation.
2. Vocal synthesis and audio preparation.
3. Real-time audio playback.

These operations have different performance characteristics and must not be treated as one synchronous process.

The programming language produces musical information. The synthesis subsystem prepares audio from that information. The scheduler and audio engine then deliver prepared material at the correct time.

This separation is fundamental to stable live coding.

### 6.1 External Synthesis Tools

Some UTAU-compatible synthesis workflows use external executables or libraries.

A resampler performs the primary sample-processing operations, such as pitch and duration changes and the application of supported flags. A wavtool combines or processes rendered audio segments into the resulting output.

Not every implementation follows exactly the same execution model. The amount of work performed by each invocation, the use of external processes, and whether one tool provides multiple functions vary between implementations.

LVCE should therefore support distinct logical interfaces for:

- Resampler operations.
- Wavtool operations.
- Integrated rendering operations.

A particular backend may implement one interface or several of them.

The application must not assume that every note always requires a separate process launch.

### 6.2 Worldline and WORLD

Worldline and WORLD must be treated as different technologies.

**Worldline** is associated with OpenUtau's UTAU-oriented rendering ecosystem. Its implementation and integrated rendering variants are relevant candidates for investigation.

**WORLD** is a separate speech analysis and synthesis framework.

Their names should not be treated as evidence that they are the same project or interchangeable backends.

LVCE should investigate Worldline and relevant integrated rendering implementations early, particularly their native integration options, API boundaries, dependencies, performance, and licensing.

However, no specific implementation should become a mandatory dependency until its suitability has been verified.

A native or in-process renderer can remove external process overhead, but it does not eliminate synthesis computation, preparation time, or latency.

### 6.3 Asynchronous Rendering

Synthesis must happen outside the real-time audio callback.

LVCE should use background workers or an equivalent asynchronous job system to:

- Launch or invoke synthesis backends.
- Prepare audio segments.
- Perform file operations.
- Manage temporary rendering files.
- Populate the audio cache.
- Cancel obsolete rendering work.
- Handle backend errors and timeouts.

The number of workers should be configurable or managed according to the host system and backend requirements.

Rendering jobs should be cancellable where possible. An obsolete render result should not overwrite a newer result for the same musical region.

### 6.4 Rendering Cache

Rendered audio should be cached to reduce unnecessary synthesis work.

Cache identity must include all relevant synthesis inputs, including:

- Voicebank identity and version.
- Sample file identity and content or modification fingerprint.
- Selected alias and phoneme.
- Pitch and duration.
- Relevant OTO parameters.
- Resampler or renderer identity and version.
- Wavtool identity and version, where relevant.
- Supported flags and vocal expressions.
- Sample rate and rendering configuration.
- Other backend-specific parameters that affect the result.

A cache key based only on pitch or note duration is insufficient.

The cache should support both memory and disk storage, with a clear invalidation policy and configurable size limits.

The cache is an optimization, not the authoritative source of project data. It must be possible to delete and rebuild it without losing the composition.

### 6.5 Partial Re-rendering

When the user modifies a project, LVCE should identify which musical regions have actually become invalid.

The application should regenerate only the affected regions whenever practical.

This process should account for dependencies between neighboring phonemes, overlaps, sample boundaries, and other synthesis operations that can cause a local edit to affect adjacent audio.

Unchanged regions should retain their valid cached audio.

### 6.6 Playback While Rendering

The application must define explicit behavior for audio that has not finished rendering when playback reaches its scheduled position.

Possible policies include:

- Continuing to use the last valid rendered version for the affected region.
- Temporarily using silence when no valid material is available.
- Applying an explicitly configured fallback.
- Reporting late rendering and missed preparation deadlines.

Unaffected prepared audio should continue playing whenever possible.

The default behavior should avoid blocking playback or waiting for a synthesis process. Any temporary use of an older render should be identifiable as a stale result rather than silently presented as the latest version.

---

# Part II — Development Description

## 7. Technical Architecture

### 7.1 Programming Language: C++23

C++23 will be the primary programming language for LVCE.

It is appropriate for the project's requirements because of its performance, control over memory and execution, native desktop integration, and established ecosystem for audio processing.

C++23 should be the project's intended language standard rather than an assumption that every C++23 library feature is universally available.

Compiler and standard-library support must be tested. Features such as `std::expected` or `std::mdspan` should only be used where the selected toolchains support them reliably and where they provide a meaningful benefit.

The project should use explicit compiler requirements and feature checks rather than relying exclusively on the compiler accepting a C++23 language-mode flag.

### 7.2 Build System: CMake

CMake will be used for project configuration and compilation.

The build configuration should:

- Require C++23.
- Avoid silently falling back to an older C++ standard.
- Keep extensions disabled unless specifically required.
- Organize the codebase into independent targets.
- Support different build configurations.
- Enable automated testing.
- Support future platform-specific targets.

The project should use `CXX_STANDARD_REQUIRED` or the equivalent strict build configuration so that unsupported compiler configurations fail visibly rather than silently compiling under an older standard.

### 7.3 Desktop Framework: Qt 6

Qt 6 is the primary desktop framework candidate.

It provides the components needed for a desktop application, including windows, menus, dialogs, events, input handling, and visual interfaces.

However, the exact Qt modules and UI composition must be selected with licensing and performance in mind.

The application should initially investigate a hybrid approach:

**Qt Widgets**
- Main application window.
- Menus and toolbars.
- Dialogs and settings.
- Dockable panels.
- Project management.
- General desktop interface.

**Qt Quick / QML**
- Piano Roll.
- Timeline and arrangement visualization.
- Automation curves.
- Pitch and phoneme visualizations.
- Other dense or highly interactive editors.

Qt Quick's retained scene graph and rendering pipeline make it worth prototyping for complex visual editors. Nevertheless, Qt Widgets and QGraphicsView should not be considered inherently too slow. Their performance depends on the implementation and workload.

The final choice should be based on prototypes and representative workloads, not assumptions.

Dense editors should avoid creating a separate heavyweight UI object for every note, grid line, or automation point. Custom drawing, batched rendering, and efficient scene representations should be considered.

### 7.4 Audio Libraries

The audio backend should be selected through practical evaluation.

Candidates include:

- **PortAudio:** Cross-platform audio I/O.
- **RtAudio:** C++-oriented cross-platform audio I/O.

The initial implementation should evaluate their platform support, device handling, latency configuration, callback behavior, and integration complexity.

The project should define an internal audio-device abstraction so that the rest of LVCE does not depend directly on one library.

**libsndfile** is a candidate for audio file reading and writing, particularly WAV-related workflows.

The audio engine itself should remain independent of the graphical interface and synthesis backend.

### 7.5 Other Libraries

Potential supporting dependencies include:

| Library or tool | Intended purpose |
|---|---|
| yaml-cpp | YAML parsing, including evaluation for USTX handling |
| Catch2 or GoogleTest | Automated testing |
| libsndfile | Audio file reading and writing |
| PortAudio or RtAudio | Audio device communication |
| Qt 6 | Desktop interface |
| CMake | Build configuration |

These are candidate technologies, not unconditional dependencies. Each dependency must be checked for maintenance, platform support, integration quality, and licensing before adoption.

The application should avoid unnecessary dependencies and should not introduce a library merely because it provides functionality that can be implemented more reliably within an existing subsystem.

---

## 8. Core Application Architecture

The source code should be divided into major architectural layers.

### 8.1 Application Layer

Responsible for:

- Application startup and shutdown.
- Main window and workspace.
- Project opening and closing.
- User settings.
- UI coordination.
- Application-level commands.
- Communication between the interface and core systems.

The application layer should not contain the implementation of musical evaluation, voicebank parsing, or audio synthesis.

### 8.2 Programming Language Layer

Responsible for:

- Lexical analysis.
- Parsing.
- Abstract Syntax Tree construction.
- Semantic analysis.
- Type checking.
- Evaluation or compilation.
- Diagnostics.
- Source mapping.
- Translation into the musical representation.

This layer should not depend on the desktop interface.

### 8.3 Musical Core

The Musical Core is the central representation of a composition.

It should describe musical information independently of how it was authored or rendered.

Its responsibilities include:

- Musical timing.
- Tracks and musical parts.
- Notes and rests.
- Phoneme events.
- Expressions and automation.
- Tempo and time-signature maps.
- Event identity.
- Source provenance.
- Non-destructive overrides.
- Relationships between musical structures.

The Musical Core should be usable by the compiler, visual editors, synthesis pipeline, and file-format adapters.

### 8.4 Voicebank Layer

Responsible for:

- Voicebank discovery and registration.
- Metadata parsing.
- File and sample resolution.
- Alias indexing.
- OTO configuration.
- Encoding compatibility.
- Voicebank validation.
- Interfaces exposed to phonemizers and synthesis backends.

It should provide a consistent internal representation of voicebanks without requiring the rest of the application to understand every external format.

### 8.5 Phonemization Layer

Responsible for:

- Language-specific pronunciation processing.
- Phoneme generation.
- Alias resolution.
- Phonetic hints.
- Dictionary handling.
- Voicebank-specific phonemization.
- Phoneme timing and alignment.

It should communicate through a stable interface with the Musical Core and Voicebank Layer.

### 8.6 Rendering Layer

Responsible for:

- Render planning.
- Backend selection.
- Resampler invocation.
- Wavtool invocation.
- Integrated renderer invocation.
- Process management.
- Rendering queues.
- Cache management.
- Partial re-rendering.
- Render diagnostics.

Rendering must remain separate from the real-time audio callback.

### 8.7 Audio Engine

Responsible for:

- Audio device management.
- Playback.
- Mixing.
- Track routing.
- Audio buffer consumption.
- Playback transport integration.
- Audio output.
- Audio-device diagnostics.

The audio engine should consume already-prepared material whenever possible.

### 8.8 Project and Interoperability Layer

Responsible for:

- Native project serialization.
- Project loading and validation.
- Version migrations.
- Autosave and recovery.
- External file references.
- USTX import/export.
- MIDI export.
- WAV export.

File-format implementations should be isolated behind dedicated adapters.

---

## 9. Core Musical Data Model

The internal model should be designed before the full programming language and visual editing systems are implemented.

The following concepts should be represented explicitly.

| Concept | Responsibility |
|---|---|
| Project | Complete composition and configuration |
| Track | Logical musical or audio track |
| Musical Part / Region | A section of musical material |
| Note | Pitch, onset, duration, lyric, and related attributes |
| Phoneme Event | Resolved phoneme and its timing |
| Expression Lane | Vocal parameter or automation information |
| Tempo Map | Tempo changes throughout the composition |
| Time Signature Map | Musical meter changes |
| Voicebank Reference | Identity and location of a voicebank |
| Source Mapping | Relationship to source code |
| Event Identity | Persistent identity of musical elements |
| Override | Non-destructive manual adjustment |
| Render Job | Work required to prepare audio |
| Rendered Clip | Prepared audio associated with a musical region |

The model should distinguish authored information from derived information.

For example, a note may be explicitly declared in source code, generated by a loop, or produced by a reusable function. The visual representation should preserve enough information to distinguish these cases.

The model must also distinguish musical time from audio time and rendering time.

A single generic timestamp is not sufficient for every subsystem.

---

## 10. Programming Language and Compiler

The language implementation should follow a conventional compiler architecture while remaining focused on musical structures.

### 10.1 Lexer

The lexer should transform source text into tokens.

It should identify:

- Keywords.
- Identifiers.
- Numeric literals.
- String literals.
- Operators.
- Punctuation.
- Comments.
- Musical literals where applicable.

Each token should retain its source location for diagnostics and source mapping.

### 10.2 Parser

The parser should transform tokens into an Abstract Syntax Tree.

It should support the language's grammar and report syntax errors with meaningful source locations.

The parser should not be responsible for deciding whether a musical expression is semantically valid.

### 10.3 Abstract Syntax Tree

The AST should represent the structure of the source program.

It should retain source locations and information needed by later compilation stages.

Where practical, AST nodes should have persistent internal identities that help maintain source relationships across edits.

### 10.4 Semantic Analysis

Semantic analysis should validate the meaning of the program.

Responsibilities include:

- Type checking.
- Identifier resolution.
- Scope handling.
- Function validation.
- Musical expression validation.
- Argument checking.
- Invalid duration or pitch handling.
- Compatibility checks for musical constructs.
- Detection of invalid or ambiguous operations.

Diagnostics should be understandable and navigable from the code editor.

### 10.5 Musical Intermediate Representation

The compiler should translate valid source code into a Musical Intermediate Representation (Musical IR).

The Musical IR is the central bridge between code and the rest of the application.

It should represent the evaluated musical result while retaining source provenance and event identity.

The IR should be independent of any particular visual editor or synthesis backend.

This separation will make it possible to add new backends, editors, and project transformations without changing the language's fundamental semantics.

### 10.6 Evaluation and Live Updates

The language evaluation system should support repeatable project evaluation and incremental updates.

Initially, correctness and predictable behavior are more important than sophisticated incremental compilation.

The first implementation can re-evaluate small projects or larger relevant sections when necessary.

However, the architecture should preserve the information that will make incremental evaluation possible later, including:

- Source locations.
- Stable syntax identities.
- Dependency information.
- Event provenance.
- Relationships between generated structures.
- Render dependencies.

The project should not implement complex AST-diffing or incremental compilation machinery prematurely. These systems should be introduced when profiling and real project workloads demonstrate the need.

### 10.7 Execution Boundaries

The language should not execute arbitrary user instructions inside the audio callback.

Loops, functions, and other computational language features should be evaluated or compiled before their resulting musical events are submitted for playback.

The language implementation should define sensible limits for runaway evaluation, excessive generation, and recursive operations.

Expensive or invalid evaluations must produce errors rather than destabilizing playback.

A future system for bounded, precompiled musical expressions may support more dynamic behavior, but it must still respect the audio engine's timing requirements.

---

## 11. Voicebank Compatibility and File Handling

Voicebank compatibility is one of the project's most important technical challenges.

### 11.1 UTAU-Compatible Voicebanks

Initial voicebank support should focus on common UTAU structures, including:

- `oto.ini`
- `character.txt`
- `prefix.map`
- Sample files.
- Alias definitions.
- Subbanks and pitch ranges.
- Relevant voicebank metadata.

The parser should validate input and provide clear diagnostics when files are incomplete, malformed, or inconsistent.

### 11.2 OTO Metadata

OTO information must be represented accurately in the internal voicebank model.

Relevant parameters include:

- Offset.
- Consonant or fixed region.
- Cutoff.
- Preutterance.
- Overlap.

These values influence sample selection, timing, and how neighboring phonemes are combined.

They must not be treated as interchangeable or reduced to a generic sample start and end time.

The implementation should preserve the original voicebank values and derive the necessary internal timing information without silently modifying the source files.

### 11.3 Text Encoding

UTAU-compatible voicebanks may contain legacy encodings.

In particular, LVCE should investigate and support configurable decoding for common encodings such as Shift-JIS and CP932, in addition to UTF-8.

The following should be treated as separate concerns:

1. Text encoding inside voicebank files.
2. Filename encoding inside archives.
3. Filesystem path resolution.
4. Unicode normalization.

An archive may have correctly decoded filenames but contain text files using a different encoding, or vice versa.

The system must not assume that all files in a voicebank use the same encoding.

Initial handling should include:

- Configurable text decoding.
- Encoding detection or user-assisted selection when necessary.
- Diagnostic previews for incorrectly decoded content.
- Separate archive filename decoding.
- Safe filesystem path resolution.
- Careful handling of case sensitivity across platforms.
- Unicode-aware string handling.

Unicode normalization must not be applied blindly to filesystem paths. Two filenames that appear visually equivalent may still refer to different underlying filesystem entries.

A useful initial encoding policy is:

| File type | Initial handling |
|---|---|
| `oto.ini` | Configurable text encoding, including CP932/Shift-JIS |
| `character.txt` | Configurable text encoding |
| `prefix.map` | Configurable text encoding |
| YAML metadata | UTF-8 unless the specific format states otherwise |
| Native LVCE projects | UTF-8 |
| Archive filenames | Separate encoding-aware decoding |

### 11.4 Voicebank File References

Voicebank samples should normally be accessed from the user's installed voicebank directory.

LVCE should store stable references to the voicebank and its relevant files.

The application should not automatically duplicate entire voicebanks into every project.

A project should be able to detect missing resources and help the user reconnect them.

---

## 12. Phonemization Architecture

Phonemization should be implemented as a modular subsystem rather than embedded inside note parsing or synthesis.

### 12.1 Phonemizer Interface

A phonemizer should receive the relevant musical context and produce phoneme events.

Depending on the language and voicebank, this may require information about neighboring notes, previous phonemes, pronunciation hints, and voicebank dictionaries.

The interface should allow different phonemizers to implement their own algorithms while returning a consistent internal representation.

### 12.2 Phonemization Resources

Potential resources include:

- Language dictionaries.
- Pronunciation dictionaries.
- Voicebank-specific alias maps.
- Phonetic hint systems.
- User-defined pronunciation overrides.
- Language-specific conversion tables.

Resource loading should be managed carefully.

Expensive dictionaries and models should not be reloaded for every note. Their lifetime should be tied to the relevant phonemizer, voicebank, or project context.

### 12.3 Manual Editing

Automatic phonemization must remain editable.

The Phoneme Editor should allow users to inspect the result, modify phoneme selection where supported, and adjust timing.

Manual changes should be represented in the project without destroying the original lyric or the phonemizer's ability to regenerate related material.

---

## 13. Musical Timing and Real-Time Scheduling

Timing requires explicit design because vocal synthesis does not begin and end exclusively at musical note boundaries.

LVCE must distinguish at least four concepts.

### 13.1 Musical Onset

The position of the note or event on the composition timeline.

It is determined by musical time, tempo, and time-signature context.

### 13.2 Acoustic Onset

The point at which the actual synthesized audio begins.

For UTAU-compatible voicebanks, preutterance may cause the sample audio to begin before the musical note's nominal onset.

Overlap may also affect how neighboring phonemes are blended.

### 13.3 Synthesis Preparation Time

The time required to prepare the audio needed for playback.

This depends on the renderer, sample, voicebank, audio configuration, and current system workload.

It is not the same as either musical onset or acoustic onset.

### 13.4 Scheduling Deadline

The latest practical time at which a render result must be ready to avoid affecting the intended playback.

The scheduler should use a lookahead window that accounts for upcoming musical events and estimated synthesis preparation time.

This lookahead should not be based on one universal maximum preutterance value.

Different voicebanks, renderers, and phoneme sequences can have different timing requirements.

### 13.5 Transport and Scheduler

The transport should manage:

- Playback position.
- Start and stop operations.
- Pause and resume.
- Loop regions.
- Tempo changes.
- Time-signature changes.
- Position-to-audio-frame conversion.

The scheduler should:

- Identify upcoming musical events.
- Determine when rendering must begin.
- Submit synthesis jobs.
- Track render readiness.
- Manage prepared audio.
- Coordinate playback updates.
- Report late or failed rendering.
- Preserve continuity when the project changes.

The scheduler should operate outside the strict real-time audio callback.

---

## 14. Audio Engine and Real-Time Constraints

The audio engine must be designed around predictable execution.

A real-time audio callback may have a very limited amount of time to process each buffer. Blocking operations can cause glitches, dropouts, or other playback failures.

The callback must not perform:

- External process creation.
- Synthesis job execution.
- File I/O.
- Unpredictable memory allocation.
- GUI operations.
- Blocking network or operating-system operations.
- Potentially blocking synchronization.

Mutexes and other blocking synchronization mechanisms should not be used casually in the callback.

Communication between the audio thread and other subsystems should use appropriate preallocated buffers, bounded queues, or other real-time-conscious mechanisms.

The audio callback should primarily perform bounded work such as:

- Reading prepared audio buffers.
- Mixing tracks.
- Applying appropriate playback-level processing.
- Handling simple transport state.
- Writing the resulting samples to the audio output buffer.

### 14.1 Thread Responsibilities

The initial architecture should distinguish the following execution contexts:

| Context | Main responsibilities |
|---|---|
| UI thread | Interface, input, visual updates |
| Compilation/evaluation workers | Parsing, semantic analysis, musical generation |
| Rendering workers | Synthesis backends and render jobs |
| Storage/cache workers | File access, persistence, cache operations |
| Audio callback | Bounded real-time audio processing |

The exact number of worker threads and their responsibilities can evolve.

The critical rule is that slow or unpredictable tasks must not block the audio callback.

### 14.2 Audio Playback and Render Handoff

Rendered audio should be prepared before its playback deadline.

The audio engine should consume prepared audio through buffers or another safe handoff mechanism.

When code changes, new project or render states should be submitted without mutating data that the audio callback is currently reading.

Immutable snapshots or carefully synchronized state handoff should be used.

A new musical state may be activated at an appropriate safe boundary, depending on the change and the current playback position.

### 14.3 Audio Effects

Built-in effects should be designed as part of the audio-processing architecture.

The initial implementation can focus on essential mixing and playback features.

More advanced effect chains, external audio-plugin hosting, and real-time parameter automation can be developed later.

Any future audio-plugin system must be evaluated for licensing, platform support, latency, and real-time safety.

---

## 15. Desktop Interface and Visual Editors

The interface should be modular and workspace-oriented.

The application should allow users to arrange the major editors and panels according to their workflow.

### 15.1 Application Shell

The main application should provide:

- Project management.
- Main menu and toolbars.
- Workspace and panel management.
- Transport controls.
- Status and diagnostic displays.
- Settings.
- Voicebank selection.
- Audio configuration.

### 15.2 Code Editor

The code editor is a first-class part of LVCE.

It should integrate directly with the language implementation and provide syntax highlighting, semantic diagnostics, source navigation, and live evaluation.

Diagnostics should be accessible from both the code editor and other relevant visual interfaces.

### 15.3 Piano Roll

The Piano Roll should display the musical notes represented in the Musical Core.

It should support selecting and editing notes, adjusting pitch and duration, changing musical placement, and visualizing relevant expressions.

It should also distinguish explicitly authored events from generated events and visually edited overrides where useful.

### 15.4 Timeline and Arrangement

The Timeline should display the composition across tracks and musical sections.

It should support navigation, arrangement editing, tempo changes, time-signature changes, and section organization.

### 15.5 Phoneme Editor

The Phoneme Editor should present the phonetic and timing details of the vocal performance.

It should allow inspection of resolved aliases, phoneme placement, and relevant OTO timing values.

### 15.6 Automation Editor

The Automation Editor should display expression curves and parameter changes.

It should support visual adjustment while preserving compatibility information about the active synthesis backend.

Not every renderer will support every expression. The interface should communicate unsupported or limited parameters.

### 15.7 Mixer and Waveform Views

The Mixer should expose the primary audio controls.

Waveform views should allow users to inspect rendered audio and understand the relationship between musical events and the actual audio material.

---

## 16. Native Project Format and Interoperability

### 16.1 Native LVCE Format

The native project format should preserve the complete project state.

It should include:

- Source code and source-file references.
- Project settings.
- Musical structure.
- Track and arrangement information.
- Tempo and time-signature maps.
- Voicebank references.
- Phonemization settings.
- Visual overrides.
- Relevant editor state where appropriate.
- Version information.
- Resource references.

Temporary render data and caches should not be treated as mandatory project content.

The native format should be versioned and support migrations between project versions.

It should also support autosave and recovery mechanisms.

### 16.2 USTX Compatibility

USTX is the project format used by OpenUtau.

LVCE should investigate and implement USTX import and export as an interoperability feature.

The format uses YAML and UTF-8, and its documented structure includes project settings, tracks, voice parts, expressions, tempos, time signatures, and other musical information.

Compatibility must account for format revisions and fields that LVCE does not support.

The implementation should:

- Parse and validate supported USTX versions.
- Preserve supported information.
- Report unsupported or partially supported fields.
- Avoid silently discarding information where possible.
- Export only information that can be represented correctly.
- Validate exported projects by opening them in OpenUtau.
- Maintain test fixtures for different USTX structures.

USTX should be treated as an external interchange format, not as the native LVCE project format.

### 16.3 MIDI Export

MIDI export should allow users to transfer the general musical structure to other applications.

MIDI can preserve information such as notes, tracks, tempo, and time signatures where supported.

It cannot represent every voicebank-specific or vocal-synthesis-specific detail.

MIDI export should therefore be considered a partial musical export rather than a complete representation of an LVCE project.

### 16.4 WAV Export

WAV export should render the composition into an audio file.

The export system should use the same synthesis and audio-processing architecture as normal playback, while allowing offline rendering when appropriate.

Export configuration should include relevant sample rate, bit depth, channel, and output options.

### 16.5 Future Formats

Additional project and audio formats may be added through dedicated adapters.

The core musical model should not be tied to a single external format.

---

## 17. Extensibility

LVCE should be designed to support future expansion.

Potential extension points include:

- Additional voicebank formats.
- Additional phonemizers.
- Additional synthesis backends.
- Additional integrated renderers.
- New audio effects.
- New visual editors.
- New import/export formats.
- Additional musical-language features.
- External tools and integrations.

Extension interfaces should be versioned and documented.

The project should avoid exposing unstable internal implementation details as permanent public APIs.

A plugin architecture should be introduced when the core interfaces are sufficiently stable. It should not be implemented prematurely merely for the sake of having a plugin system.

---

# 18. Development Roadmap

The roadmap defines an implementation order based on technical dependencies.

It does **not** reduce the final product scope. Advanced language features, additional backends, expanded visual editors, and extensibility remain part of the long-term project.

The phases may overlap where appropriate, especially when prototypes provide information needed by multiple subsystems.

## Phase 1 — Foundations and Technical Validation

**Objective:** Establish the development environment and validate the most important architectural assumptions.

Tasks:

- Create the C++23 and CMake project structure.
- Establish compiler and build requirements.
- Set up automated testing.
- Establish the initial Qt 6 application shell.
- Evaluate PortAudio and RtAudio.
- Verify audio output and device handling.
- Investigate UTAU resampler and wavtool invocation behavior.
- Test at least one representative UTAU-compatible synthesis workflow.
- Investigate Worldline and relevant integrated rendering implementations.
- Examine the USTX structure and its major data concepts.
- Create a dependency and licensing inventory.
- Establish preliminary platform and compatibility targets.

A small command-line or prototype application should be used to validate the synthesis and audio pipeline before large portions of the desktop interface are built.

**Completion criteria:**

- Reproducible build.
- Working test infrastructure.
- Confirmed audio-device prototype.
- Documented synthesis-backend findings.
- A verified initial compatibility test case.
- Preliminary dependency and licensing records.

## Phase 2 — Core Project Model and Musical IR

**Objective:** Establish the internal representation of a composition.

Tasks:

- Define the native project model.
- Define tracks, parts, notes, and musical timing.
- Implement tempo and time-signature maps.
- Define phoneme and expression structures.
- Introduce stable event identity.
- Implement source-provenance data structures.
- Design the non-destructive override model.
- Define project serialization requirements.
- Create unit tests for time conversion and musical operations.

**Completion criteria:**

- A composition can be represented independently of the user interface.
- Musical timing is consistent.
- The model can distinguish authored and generated material.
- Event identity and provenance are represented.
- The model can be serialized and restored.

## Phase 3 — Voicebank Management and Phonemization

**Objective:** Implement the initial UTAU-compatible voicebank layer.

Tasks:

- Voicebank discovery and registration.
- `oto.ini` parsing.
- `character.txt` parsing.
- `prefix.map` support.
- Sample path resolution.
- Alias indexing.
- OTO metadata representation.
- Text encoding configuration.
- CP932 and Shift-JIS compatibility.
- Archive filename encoding investigation.
- Voicebank validation and diagnostics.
- Initial phonemizer interface.
- Initial language-specific phonemization.
- Manual phoneme correction support.

**Completion criteria:**

- Representative voicebanks can be loaded and inspected.
- OTO information is preserved correctly.
- Common legacy encodings are handled.
- Samples and aliases can be resolved.
- Basic lyric-to-phoneme processing works through the internal interface.

## Phase 4 — Synthesis Backends and Rendering Pipeline

**Objective:** Build a reliable asynchronous rendering system.

Tasks:

- Define the resampler interface.
- Define the wavtool interface.
- Define an integrated renderer interface.
- Implement the first UTAU-compatible backend adapters.
- Implement external process management.
- Support job cancellation and timeout handling.
- Implement temporary render-file management.
- Implement asynchronous render queues.
- Implement audio caching.
- Implement cache-key construction and invalidation.
- Implement partial re-rendering.
- Add render diagnostics.
- Investigate native or embedded rendering candidates.

**Completion criteria:**

- Musical events can be translated into synthesis jobs.
- A supported backend can produce rendered audio.
- Rendering does not execute inside the audio callback.
- Results are cached correctly.
- Changing one musical region does not unnecessarily regenerate the entire project.
- Failures and obsolete jobs are handled safely.

## Phase 5 — Programming Language and Compiler

**Objective:** Build the initial complete language pipeline.

Tasks:

- Define the language grammar.
- Implement the lexer.
- Implement the parser.
- Define the AST.
- Implement semantic analysis.
- Implement type checking for the initial type system.
- Implement musical primitives.
- Implement musical expressions and basic variables.
- Implement functions and reusable patterns.
- Implement basic loops and conditionals.
- Translate programs into Musical IR.
- Preserve source locations and provenance.
- Implement useful diagnostics.
- Add compiler tests and example projects.

**Completion criteria:**

- Valid programs generate the intended musical representation.
- Invalid programs produce useful diagnostics.
- Generated events retain source provenance.
- The language can express representative vocal compositions.
- The compiler remains independent of Qt and the synthesis implementation.

## Phase 6 — Audio Engine and Transport

**Objective:** Establish reliable playback of prepared vocal audio.

Tasks:

- Finalize the initial audio-device abstraction.
- Implement playback.
- Implement transport controls.
- Implement buffer management.
- Implement track mixing.
- Implement audio routing.
- Integrate the rendering cache with playback.
- Implement safe render-to-playback handoff.
- Add basic effects and output controls.
- Implement playback diagnostics.
- Test under varying system load.

**Completion criteria:**

- Prepared audio plays correctly.
- Audio playback is independent of the UI thread.
- The callback avoids blocking and unpredictable work.
- Transport operations function reliably.
- Playback continues while unrelated rendering jobs execute.

## Phase 7 — Desktop Application and Code Editor

**Objective:** Build the main user-facing desktop environment.

Tasks:

- Implement the main window.
- Implement project creation and loading.
- Implement workspace management.
- Integrate the language compiler.
- Build the code editor.
- Add syntax highlighting.
- Add compiler diagnostics.
- Add source navigation.
- Add live evaluation controls.
- Integrate voicebank and audio configuration panels.

**Completion criteria:**

- Users can create and open projects.
- Source code can be edited and evaluated inside the application.
- Compiler feedback is visible and navigable.
- The application can connect the code pipeline to the musical model.

## Phase 8 — Visual Editors and Synchronization

**Objective:** Implement the visual composition environment.

Tasks:

- Piano Roll.
- Timeline and arrangement editor.
- Phoneme Editor.
- Automation Editor.
- Mixer interface.
- Waveform views.
- Source-to-event navigation.
- Visual editing of explicit musical elements.
- Non-destructive generated-event overrides.
- Materialization and baking.
- Identity reconciliation.
- Conflict and orphaned-override handling.
- Evaluate Qt Widgets and Qt Quick composition through representative performance tests.

**Completion criteria:**

- Visual editors operate on the shared musical model.
- Explicit musical elements can be edited visually.
- Generated elements can receive safe non-destructive adjustments.
- Materialization works.
- Ambiguous source mappings are handled explicitly.
- Code and visual editors remain coherent across updates.

## Phase 9 — Live Coding and Advanced Scheduling

**Objective:** Integrate the complete live editing, rendering, and playback workflow.

Tasks:

- Continuous or configurable live evaluation.
- Dependency-aware musical updates.
- Incremental evaluation improvements.
- Scheduler lookahead.
- Synthesis preparation deadlines.
- Safe project-state replacement.
- Partial render invalidation.
- Playback fallback policies.
- Late-render diagnostics.
- Stress tests for editing during playback.
- Performance analysis and optimization.

**Completion criteria:**

- Code updates can be applied during playback.
- Only affected material is regenerated where practical.
- The audio callback remains independent of rendering operations.
- Playback continuity is predictable.
- Missed rendering deadlines are handled explicitly.

## Phase 10 — Interoperability and Expanded Language

**Objective:** Expand compatibility and language capabilities.

Tasks:

- USTX import.
- USTX export.
- OpenUtau compatibility validation.
- MIDI export.
- More audio export options.
- Additional phonemizers.
- Expanded voicebank support.
- Additional synthesis backends.
- Advanced type-system capabilities.
- Generics.
- Type inference.
- Modules.
- Enums.
- Pattern matching.
- Additional reusable abstractions.
- Advanced musical and expression constructs.

**Completion criteria:**

- Supported external formats round-trip with documented limitations.
- Advanced language features have tests and documentation.
- Additional backends can be integrated through stable interfaces.
- The internal architecture remains independent of external formats.

## Phase 11 — Hardening, Distribution, and Long-Term Extensibility

**Objective:** Prepare LVCE for stable public use and continued development.

Tasks:

- Comprehensive compatibility testing.
- Performance profiling.
- Memory and resource management review.
- Long-session playback testing.
- Project recovery and migration testing.
- Dependency license review.
- Installer and packaging development.
- Documentation.
- User-facing error handling.
- Accessibility and usability improvements.
- Stable extension interfaces.
- Release and update strategy.
- Future platform support.

**Completion criteria:**

- The application can be built and packaged reproducibly.
- Supported platforms and dependencies are documented.
- Known compatibility limitations are explicit.
- Project files remain reliable across supported versions.
- Distribution complies with the licenses of included dependencies.

---

## 19. Testing and Quality Assurance

Testing must be part of development from the beginning.

The project should use several levels of testing.

### 19.1 Unit Tests

Unit tests should cover:

- Lexer behavior.
- Parser behavior.
- Semantic analysis.
- Type checking.
- Musical time calculations.
- Tempo conversion.
- Note and phoneme generation.
- Source mapping.
- Event identity.
- Override behavior.
- OTO parsing.
- Encoding conversion.
- Voicebank path resolution.
- Cache-key generation.
- Serialization and deserialization.

### 19.2 Integration Tests

Integration tests should verify:

- Voicebank loading.
- Phonemization.
- Resampler invocation.
- Wavtool invocation.
- Integrated renderer behavior.
- Render caching.
- Partial rendering.
- Audio output integration.
- Project loading and saving.
- USTX import/export.

Tests should use controlled fixtures and voicebank resources whose use is permitted.

### 19.3 Rendering Tests

Rendering tests should check:

- Correct sample selection.
- Correct parameter forwarding.
- Timing behavior.
- Pitch and duration changes.
- Expression handling.
- Render output validity.
- Cache correctness.
- Reproducibility where the backend allows it.

Audio comparisons should account for differences between architectures, renderers, and floating-point behavior. Exact binary equality should not be assumed where it is not technically appropriate.

### 19.4 Real-Time Tests

Real-time testing should include:

- Callback execution time.
- Audio buffer underruns and overruns.
- Playback under high CPU load.
- Playback during code evaluation.
- Playback during synthesis.
- Playback during project saving.
- Buffer and queue behavior.
- Long-running playback sessions.
- Rapid edits during playback.

The goal is to identify glitches, missed deadlines, and synchronization problems before public releases.

### 19.5 Visual and Synchronization Tests

Tests should cover:

- Direct editing of explicit notes.
- Visual overrides of generated notes.
- Code changes affecting generated events.
- Stable identity reconciliation.
- Materialization.
- Undo and redo.
- Orphaned overrides.
- Ambiguous mappings.
- Project save and reload.

### 19.6 Interoperability Tests

The project should maintain representative USTX and MIDI fixtures.

Exported USTX projects should be tested in OpenUtau for the supported feature subset.

MIDI exports should be validated for notes, tempo, time signatures, and track structure.

---

## 20. Licensing and Distribution

LVCE should remain free to develop and use.

All dependencies must be reviewed for license compatibility before inclusion in distributed builds.

### 20.1 Qt Licensing

Qt is available under several licensing models, including LGPL and GPL open-source licensing options.

The open-source licensing of Qt is not uniform across every module.

Some Qt modules are GPL-only for open-source users, while others may be available under LGPL terms.

The exact module list must be checked for the specific Qt version used by LVCE.

For example, the Qt 6.12 licensing documentation identifies modules such as Qt Graphs and Qt Quick 3D among its GPLv3 modules. This list should not be treated as permanent across different Qt versions.

If LVCE is intended to remain under a license incompatible with GPL-only Qt modules, those modules must not be used under the GPL-only option.

LGPL use does not automatically require LVCE's entire source code to be made public. However, it carries obligations relating to the Qt libraries, notices, source availability, modifications, and users' ability to replace or modify the relevant libraries.

The project should maintain a Qt-specific compliance checklist and review the actual distribution model before release.

### 20.2 Other Dependencies

Every external library and tool should have a license record.

The inventory should include:

- Library name.
- Version.
- License.
- Distribution requirements.
- Required notices.
- Source-code obligations, if applicable.
- Whether modifications are made.
- Whether binaries are redistributed.
- Platform-specific requirements.

Dependencies should be selected based on both technical quality and licensing compatibility.

### 20.3 Voicebank Distribution

LVCE should not bundle or redistribute voicebanks unless the relevant license explicitly allows it.

Users should be able to connect their own locally installed voicebanks.

The application should not assume that a voicebank is free to distribute merely because it is freely downloadable.

### 20.4 Repository and Application Distribution

The visibility of LVCE's development repository and the distribution of the compiled application are separate decisions.

The application can be distributed independently of whether the development repository is public or private, provided all dependency and licensing obligations are satisfied.

### 20.5 Paid Services

The core application should not require paid software, APIs, subscriptions, or cloud services.

Development tools and dependencies should prioritize free and open-source alternatives.

---

## 21. Important Architectural Constraints

The following requirements are considered fundamental to the project's design.

1. The Musical Core must be independent of the UI and synthesis backends.
2. The programming language must compile or evaluate into a structured musical representation.
3. Generated musical events must retain source provenance.
4. Event identity must support reliable visual overrides and code updates.
5. Visual editing must not silently destroy procedural source structures.
6. Voicebank parsing must handle legacy encodings and platform-specific paths.
7. Phonemization must be modular and extensible.
8. Resampler, wavtool, and integrated renderer roles must be represented separately, even when one implementation provides multiple roles.
9. Synthesis must run outside the real-time audio callback.
10. Rendering must support caching and selective regeneration.
11. Musical onset, acoustic onset, synthesis preparation time, and scheduling deadlines must be distinct concepts.
12. Playback must not wait for arbitrary synthesis or file operations.
13. The native project format must preserve source code and non-destructive edits.
14. External file formats must be handled through dedicated adapters.
15. Dependencies must be checked for both technical suitability and license compatibility.
16. C++23 support must be verified against the actual toolchains used.
17. Incremental compilation should be designed for, but sophisticated optimization should be implemented only when justified.
18. Compatibility claims must be supported by actual testing.

---

## 22. Decisions and Areas Requiring Validation

Some architectural choices are established, while others should remain open until prototypes provide sufficient evidence.

### 22.1 Established Project Decisions

- The official name is LVCE — Live Voice Coding Environment.
- LVCE is a code-driven virtual vocal composition and live coding environment.
- The project has a long-term scope and is not restricted to a minimal UTAU editor.
- C++23 is the primary programming language.
- CMake is the build system.
- Qt 6 is the primary desktop framework candidate.
- UTAU-compatible voicebanks are the initial compatibility focus.
- The programming language and Musical Core are central architectural components.
- The system will support code and visual editing.
- Synthesis and real-time audio playback are separate subsystems.
- The project will use asynchronous synthesis preparation and caching.
- The application will have its own native project format.
- USTX, MIDI, and WAV are interoperability targets.
- The core application should remain free and local-first.

### 22.2 Decisions Requiring Prototypes or Further Investigation

- Final Qt module selection and licensing audit.
- Qt Widgets versus Qt Quick responsibilities.
- PortAudio versus RtAudio.
- The first supported operating systems and compatibility matrix.
- Exact external resampler and wavtool support.
- Worldline and integrated renderer suitability.
- Whether a particular renderer should be embedded, invoked externally, or supported through both approaches.
- The exact LVCE language grammar and evaluation model.
- The native project serialization format.
- The initial plugin API and its versioning strategy.
- Advanced audio effect and plugin support.
- Additional voicebank formats beyond the initial UTAU-compatible scope.
- Exact performance targets for live coding, synthesis preparation, and playback.

These are deliberate engineering decisions, not omissions from the project's vision.

---

## 23. Long-Term Vision

The long-term goal is to develop LVCE into a complete and extensible environment for virtual vocal composition and musical programming.

The project should eventually allow users to:

- Create complete vocal compositions through code.
- Build reusable musical structures and procedural arrangements.
- Work with multiple voicebanks.
- Use multiple phonemization strategies.
- Select between different synthesis backends.
- Edit compositions through synchronized visual tools.
- Modify code while audio is playing.
- Adjust individual generated events without losing their procedural source.
- Manage detailed phoneme timing and vocal expressions.
- Mix and export completed compositions.
- Exchange projects with compatible external applications.
- Extend the application through additional tools and backends.

LVCE should not be limited to a single voicebank format or synthesis engine.

Its language, musical representation, rendering pipeline, and visual environment should provide a foundation that can evolve as vocal synthesis and musical programming technologies develop.

The defining characteristic of LVCE is the integration of these systems into one coherent environment: a place where musical composition can be expressed as code, understood visually, rendered through flexible synthesis technologies, and modified interactively while preserving the structure and intent of the original project.

**LVCE — Live Voice Coding Environment**  
*A code-driven desktop environment for virtual vocal synthesis, musical programming, and live coding.*

---

# References and Technical Sources

The following documentation informed the compatibility, format, audio, UI, and licensing requirements in this specification. These sources are technical references, not declarations of LVCE compatibility or endorsements of a particular dependency.

1. **OpenUtau — Resamplers and Wavtools**  
   https://github.com/openutau/OpenUtau/wiki/Resamplers-and-Wavtools  
   Reference for the distinction between resamplers and wavtools, backend capabilities, and existing rendering workflows.

2. **OpenUtau — Voicebank Development**  
   https://github.com/openutau/OpenUtau/wiki/Voicebank-Development  
   Reference for OTO metadata and the role of offset, overlap, preutterance, consonant, and cutoff.

3. **OpenUtau — Installation and Voicebank Encoding**  
   https://github.com/openutau/OpenUtau/wiki/Install  
   Reference for voicebank installation, encoding selection, and compatibility considerations.

4. **OpenUtau — FAQ**  
   https://github.com/openutau/OpenUtau/wiki/FAQ  
   Reference for filename encoding, text encoding, platform compatibility, and rendering architecture.

5. **OpenUtau — USTX File Format**  
   https://github.com/openutau/OpenUtau/wiki/USTX-file-format  
   Reference for USTX structure, YAML encoding, timing, tracks, voice parts, and expressions.

6. **OpenUtau — Phonemizers**  
   https://github.com/openutau/OpenUtau/wiki/Phonemizers  
   Reference for phonemization approaches and voicebank-specific behavior.

7. **Qt 6.12 — Licensing**  
   https://doc.qt.io/qt-6/licensing.html  
   Reference for Qt module licensing distinctions.

8. **Qt — Obligations of the GPL and LGPL**  
   https://www.qt.io/development/open-source-lgpl-obligations  
   Reference for open-source licensing obligations when distributing Qt-based applications.

9. **Qt 6.12 — Qt Quick Scene Graph**  
   https://doc.qt.io/qt-6/qtquick-visualcanvas-scenegraph.html  
   Reference for retained rendering, scene graph architecture, and threaded rendering behavior.

10. **PortAudio — Callback Documentation**  
    https://portaudio.com/docs/v19-doxydocs/portaudio_8h.html  
    Reference for real-time callback constraints and operations that should not be performed inside audio callbacks.

11. **PortAudio — Callback Guidelines**  
    https://github.com/PortAudio/portaudio/wiki/Tips_Callbacks  
    Reference for callback communication and real-time-safe design considerations.

12. **CMake — CXX_STANDARD**  
    https://cmake.org/cmake/help/latest/prop_tgt/CXX_STANDARD.html  
    Reference for configuring and enforcing the intended C++ language standard.

13. **Clang — C++ Status**  
    https://clang.llvm.org/cxx_status

14. **GCC — C++ Standards Support**  
    https://gcc.gnu.org/projects/cxx-status.html

15. **Microsoft C++ — C++23 Support in MSVC Build Tools**  
    https://devblogs.microsoft.com/cppblog/msvc-build-tools-version-14-52-release-candidate-now-available/

---

**Document End — LVCE Official Project Specification, Version 1.0**
