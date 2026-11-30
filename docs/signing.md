# Signing the Windows downloads (free, through SignPath)

Unsigned programs make Windows SmartScreen and some antivirus tools warn or block ("Windows protected your PC", "Error 5: Access is denied"). The SignPath Foundation signs open-source projects for free. The build is already set up for it: once the two secrets below exist, every build signs `OmniChain.exe`, `OmniChain.clap`, the DLL inside `OmniChain.vst3`, and the installer. Until then, builds carry on unsigned exactly as before.

## 1. Apply (about 15 minutes, then a wait of days to a few weeks)

1. Go to <https://signpath.org/apply> and fill in the form for **davepomerlo/omnichain**.
   - Licence: GPLv3 (an OSI-approved licence, which is required).
   - Builds: GitHub Actions, from the public repository (required: they only sign what CI built).
   - Describe it as "a free multi-effects audio plugin and standalone app for guitar".
2. They review the project and may ask for small changes, such as a code-signing policy page. If they do, add a short section to the README that says which files are signed, by whom (SignPath Foundation) and that only GitHub Actions builds are signed.

## 2. Set up the project in SignPath (once you're accepted)

In the SignPath web app:

1. **Project**: create one with the slug `omnichain` and link it to the GitHub repository (they call this a "trusted build system": choose GitHub.com).
2. **Artifact configurations**: create two, and paste in the files from this repository:
   - slug `binaries` with `installer/signpath/binaries.xml`
   - slug `installer` with `installer/signpath/installer.xml`
3. **Signing policies**: you'll have `test-signing` (a test certificate, signed automatically) and `release-signing` (the real certificate). The build uses `release-signing` only for releases (`inputs[release]`) and `test-signing` for everything else. For release-signing, SignPath asks someone to approve each request by e-mail or in the web app; approve it and the build carries on.
4. **API token**: create a CI user, give it "submitter" rights on both policies, and copy its API token. Also copy your **organization ID** (shown in the web app's settings).

## 3. Add two secrets to GitHub

On GitHub: **davepomerlo/omnichain > Settings > Secrets and variables > Actions > New repository secret**

| Name | Value |
| --- | --- |
| `SIGNPATH_API_TOKEN` | the CI user's API token |
| `SIGNPATH_ORGANIZATION_ID` | your organization ID |

Never paste these anywhere else (not in chats, issues or files).

## 4. Check it

Start a build (push anything, or run the workflow by hand). In the Windows job you'll see "Sign the app and plugins (SignPath)" and "Sign the installer (SignPath)" run, and the lines after them print `Status: Valid` with the certificate's name. On your PC, right-click the downloaded installer > **Properties > Digital Signatures** shows the signature.

SmartScreen may still warn for the first few hundred downloads of a new certificate. That fades as the signed installer builds a reputation.

## macOS

Apple signing needs a paid Apple Developer account, so the Mac downloads stay ad-hoc signed for now. Mac users open them once with right-click > Open (the README explains this).
