## Summary

<!-- Describe what this PR changes and why. Link any related issue below. -->

Fixes #

## Affected Solvers / Components

- [ ] MUMPS
- [ ] Intel oneMKL PARDISO
- [ ] SPOOLES
- [ ] Apple Accelerate
- [ ] CMake / Build system
- [ ] Installers (`install.sh` / `install.ps1`)
- [ ] Documentation / Tests

## Local Verification

<!-- List the build configuration(s) and test decks or suites you ran locally. -->

- Build configuration:
- Tests run:

## CI Notes

- Pull requests to `main` automatically run the official CalculiX verification suite across macOS (Accelerate), Linux x64/ARM64 (MUMPS, PARDISO, SPOOLES), and Windows MSYS2 (MUMPS), with zero-regression checks against `test_NewLib/ci_known_failures/`.
- First-time contributor PRs require a maintainer to approve the workflow run before CI executes.

## AI-Assisted Contribution Disclosure (Optional)

<!-- If AI tools were used, briefly note them and confirm you have reviewed and take responsibility for the changes. -->
