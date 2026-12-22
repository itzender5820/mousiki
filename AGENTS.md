This document defines the development rules, architectural expectations, coding standards, and operational constraints for AI coding agents working on Mousiki.
- All agents must follow these instructions before modifying the project.

---

1. Project Overview

Project: Mousiki
Purpose: Music player application.
Agents must inspect the existing repository before making assumptions about its architecture, technology stack, dependencies, or implementation.
Do not invent existing functionality, files, APIs, or architectural components.

2. Core Principles
Follow these principles in order:

1. Correctness over implementation speed.
2. Maintainability over unnecessary abstraction.
3. Reliability over experimental shortcuts.
4. Minimal changes over unnecessary refactoring.
5. Explicit behavior over implicit assumptions.
6. Consistency with existing architecture over personal preferences.

Do not introduce complexity without a concrete requirement.

3. Repository Inspection
Before modifying anything:

- Inspect the repository structure.
- Read the relevant source files.
- Identify existing architectural patterns.
- Inspect dependency and build configuration.
- Check existing tests and documentation.
- Identify potential dependencies between affected components.

Never assume a file's contents based solely on its filename.

4. Architecture Rules

- Respect the existing architectural boundaries.
- Keep business logic separate from presentation logic where the architecture supports it.
- Avoid unnecessary circular dependencies.
- Prefer modular, reusable components.
- Avoid tightly coupling unrelated subsystems.
- Do not duplicate existing functionality.
- Keep interfaces and contracts consistent.

Do not introduce a new architectural pattern without a clear technical justification.

5. Coding Standards

- Write readable, maintainable code.
- Use descriptive names for variables, functions, classes, and modules.
- Avoid unexplained magic numbers and hardcoded configuration.
- Handle errors explicitly.
- Avoid unnecessary global state.
- Keep functions focused on a single responsibility.
- Remove dead code when directly relevant to the requested change.
- Follow the formatting and linting conventions already established in the repository.

Do not reformat unrelated files.

6. Dependency Management

Before adding a dependency:

1. Check whether existing dependencies already provide the functionality.
2. Evaluate maintenance status and compatibility.
3. Consider dependency size and security implications.
4. Prefer standard-library solutions when reasonable.
5. Explain why the dependency is necessary.

Never silently add, remove, or upgrade dependencies.

7. Error Handling

Follow the error-code specification documented in "SUPPORT.md".

Requirements:

- Use existing error codes whenever applicable.
- Never reuse an assigned error code.
- Never invent codes without checking the registry.
- Follow the established message formatting convention.
- Never expose sensitive information in user-facing errors.
- Preserve diagnostic information in internal logs.
- Handle recoverable failures without unnecessarily terminating the application.

Unexpected internal failures must follow the "SYS" error-code conventions.

8. Security Requirements

- Never hardcode credentials, API keys, or tokens.
- Never expose secrets in logs or error messages.
- Validate untrusted input.
- Avoid unsafe file operations.
- Respect filesystem permissions.
- Do not disable security checks to make tests pass.
- Avoid executing untrusted input.
- Do not introduce unnecessary network communication.

9. Performance Requirements

- Avoid unnecessary memory allocations.
- Avoid blocking critical execution paths.
- Avoid unnecessary background tasks.
- Prevent resource leaks.
- Release file handles, streams, and audio resources correctly.
- Avoid redundant filesystem scans.
- Consider performance when processing large music libraries.

Performance optimizations must not compromise correctness.

10. Testing Requirements

After implementing changes:

- Run relevant tests.
- Run the project build when possible.
- Run available formatting and linting checks.
- Test affected functionality.
- Check error-handling paths.
- Check for regressions in related components.

Never claim that tests passed unless they were actually executed successfully.

If tests cannot be executed, explicitly explain why.

Do not modify tests merely to hide implementation failures.

11. Documentation Requirements

When changing functionality:

- Update relevant documentation.
- Update "SUPPORT.md" when introducing or modifying error codes.
- Update configuration documentation when changing settings.
- Document new public interfaces.
- Keep examples consistent with actual implementation.

Do not document functionality that has not been implemented.

12. Git and Change Management

- Do not overwrite unrelated user changes.
- Do not delete files without justification.
- Do not perform destructive Git operations without explicit authorization.
- Do not commit or push unless explicitly requested.
- Keep changes focused on the requested task.
- Preserve existing project conventions.

13. Prohibited Actions

Agents must not:

- Rewrite entire subsystems for minor changes.
- Introduce unnecessary dependencies.
- Silently change public interfaces.
- Remove existing features without authorization.
- Ignore existing error-handling conventions.
- Invent test results.
- Modify unrelated files without justification.
- Make architectural decisions based on assumptions.

14. Implementation Workflow

For every requested task, follow this sequence:

1. Understand — Identify the actual requirement.
2. Inspect — Examine relevant files and dependencies.
3. Plan — Determine the smallest reliable implementation.
4. Implement — Make focused changes.
5. Validate — Run appropriate tests and checks.
6. Review — Inspect the final changes for regressions.
7. Report — Summarize modifications, validation, and known limitations.

For complex tasks, explain the implementation plan before making substantial architectural changes.

15. Final Response Format

After completing a task, report:

Changes

- What was modified.
- Which files were affected.

Validation

- Tests executed.
- Build and lint results.

Limitations

- Known issues.
- Unverified behavior.
- Remaining work.

Be precise. Never claim completion when implementation or validation remains incomplete.
