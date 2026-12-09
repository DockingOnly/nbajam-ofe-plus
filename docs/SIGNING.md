# Signing the launcher (SignPath Foundation)

Windows SmartScreen warns about `NBA Jam OFE+ Launcher.exe` because it is downloaded and
unsigned. Only the launcher needs a signature. `nbajam.exe` is compiled on the player's PC, so it
never carries the "downloaded from the internet" mark that SmartScreen checks.

The SignPath Foundation signs open-source projects for free. Its rules are at
<https://signpath.org/terms>. Here is what they mean for this project:

- **An OSI-approved licence that GitHub recognises.** `LICENSE` is plain MIT. The note that the
  licence covers only this project's code, not EA's game, lives in the README's License section,
  because any extra text in `LICENSE` makes GitHub report the licence as "Other".
- **Built in CI.** The signed exe must come from a GitHub-hosted runner.
  [.github/workflows/launcher.yml](../.github/workflows/launcher.yml) builds it there, with the
  same publish settings as `tools/make_release.ps1`.
- **Every signature is approved by hand** on signpath.io, by an Approver (below).
- **A code signing policy on the project page:** the README's "Code signing policy" section.
- **Privacy:** anything that contacts a server the player didn't choose has to be described and
  possible to turn off. The launcher's update check is the only one; everything else runs when the
  player clicks for it (README, "Code signing policy").
- **MFA** on GitHub and SignPath for everyone on the team.

This follows the 3on3NHL port's application (`E:\Dev\3on3NHL-recomp\docs\SIGNING.md`). If
SignPath approved that one, ask them whether this project can join the same organization instead
of being a new application.

## 1. Before applying

Reviewers look at the repository, so these must be on GitHub first:

- [ ] `LICENSE` is plain MIT, and the repository page shows "MIT license".
- [ ] The README has its "Code signing policy" section.
- [ ] `.github/workflows/launcher.yml` builds the launcher (PH-1 in
      CONTINUED_CONTENT_AND_POLISH.md), and a run on main has passed.
- [ ] MFA is on for the GitHub account.

All three files are free of online-play code, so they can go out on their own, cut onto
origin/main the same way a release is.

## 2. Apply

Apply at <https://signpath.org/apply>. The form has a reCAPTCHA and asks for your name and email,
so the maintainer fills it in. Here are draft answers, in the form's order:

| Field | Answer |
| --- | --- |
| Project Name | NBA Jam OFE+ |
| Repository URL | https://github.com/DockingOnly/nbajam-ofe-plus |
| Homepage URL | https://github.com/DockingOnly/nbajam-ofe-plus |
| Download URL | https://github.com/DockingOnly/nbajam-ofe-plus#code-signing-policy (the form wants a page that mentions SignPath; the README's Get started section links the releases) |
| Privacy Policy URL | https://github.com/DockingOnly/nbajam-ofe-plus#code-signing-policy |
| Wikipedia URL | (leave empty) |
| Tagline | An open-source launcher that builds a native PC port of NBA JAM: On Fire Edition from the player's own copy of the game. |
| Category | Games (or the closest the list offers) |
| Description | A Windows launcher for a fan-made, MIT-licensed PC port of the Xbox 360 game NBA JAM: On Fire Edition, made with the ReXGlue static recompiler. It ships no game code or data. It unpacks the player's own Xbox Live Arcade package, compiles the PC version from it on their PC, then starts it. The only file to sign is the launcher, `NBA Jam OFE+ Launcher.exe`, built by GitHub Actions. (The form asks for no version-specific features or dependencies here.) |
| Reputation | Public releases since December 2026, 10 so far, with about 800 downloads: https://github.com/DockingOnly/nbajam-ofe-plus/releases. The release works in RecompLauncher (https://recomplauncher.com), and the maintainer also publishes the 3on3NHL port. |
| Maintainer Type | Individual |
| Build System | GitHub Actions |
| First / Last Name, Email | the maintainer's own (this becomes the SignPath account) |
| Company Name | (leave empty) |
| Primary Discovery Channel | however you found it |
| reCAPTCHA, Code of Conduct, storing your data | yours to tick: the Code of Conduct and the data consent are required; other communications from SignPath are optional |

Update the release and download counts on the day you apply: `gh release list` gives the
releases, and `gh api repos/DockingOnly/nbajam-ofe-plus/releases --jq "[.[].assets[].download_count] | add"`
gives the downloads.

## 3. Set up SignPath (after approval)

1. In SignPath, add the **GitHub.com trusted build system** to the organization, link it to the
   project, and install the SignPath GitHub App on this repository.
2. Give the project an **artifact configuration** for the zip that `actions/upload-artifact`
   makes, with the exe at its root:

   ```xml
   <artifact-configuration xmlns="http://signpath.io/artifact-configuration/v1">
     <zip-file>
       <pe-file path="NBA Jam OFE+ Launcher.exe" product-name="NBA Jam OFE+">
         <authenticode-sign/>
       </pe-file>
     </zip-file>
   </artifact-configuration>
   ```

   The product name comes from `<Product>` in `launcher/NbaJamLauncher.csproj`; keep them the
   same.
3. Add a **release signing policy** that needs manual approval.
4. In this repository's **Settings → Secrets and variables → Actions**, add:
   - the secret `SIGNPATH_API_TOKEN`, a SignPath API token with submitter permission;
   - the variables `SIGNPATH_ORGANIZATION_ID`, `SIGNPATH_PROJECT_SLUG` and
     `SIGNPATH_SIGNING_POLICY_SLUG`.

   Until `SIGNPATH_ORGANIZATION_ID` is set, the workflow builds the launcher and stops there.

## 4. Release with the signed launcher

1. Bump `<Version>` and commit as usual.
2. Push the `v<version>` tag. The Launcher workflow builds the exe and sends it to SignPath.
   Approve the request on signpath.io, and the run then uploads the signed launcher.
3. Download it and build the release around it:

   ```powershell
   gh run download <run id> -n <signed artifact name> -D out\ci-launcher
   pwsh tools/make_release.ps1 -LauncherExe "out\ci-launcher\NBA Jam OFE+ Launcher.exe" -Zip
   ```

   `make_release.ps1` must refuse an exe whose version differs from the release or whose
   signature isn't valid. NHL's `make_release.ps1` has this `-LauncherExe` option; this
   project's doesn't yet, so port it before the first signed release.

SmartScreen also weighs how many people have run a file, so the first signed releases can still
show a milder warning for a while. The "Unknown publisher" warning goes away straight away.
