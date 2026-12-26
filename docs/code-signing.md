# Code Signing Policy

The Windows files aren't signed yet, so a browser or Windows may [warn about the download](troubleshooting.md#your-browser-or-windows-warns-about-the-download). Until they are, you can check where a file came from.

## Check Where a File Came From

From version 2.1.0, every file we add to the [releases page](https://github.com/coreydwillis/brain-tumbler/releases) has a GitHub attestation. It proves that the file was built on GitHub by this project and hasn't changed since. The **Source code** archives that GitHub adds by itself have none. With the [GitHub CLI](https://cli.github.com/) installed and signed in, run:

```sh
gh attestation verify <file> --repo coreydwillis/brain-tumbler
```

It fails if the file was changed or came from somewhere else. It isn't a Windows signature, so it doesn't stop the warnings.

## How Releases Are Made

- The source is this repository, [coreydwillis/brain-tumbler](https://github.com/coreydwillis/brain-tumbler). The relay program comes from [psynet-server](https://github.com/coreydwillis/psynet-server), by the same maintainer.
- Only the [release workflow](https://github.com/coreydwillis/brain-tumbler/blob/main/.github/workflows/release.yml) builds release files, on GitHub's machines. Files built on anyone's own computer aren't published.
- Outside code in the Windows files is downloaded from its own project and checked against a fixed SHA-256. It's listed in the [third-party notices](../THIRD_PARTY_NOTICES.md).

## Roles

| Role | Who |
| :--- | :--- |
| Author, reviewer and approver | [Corey Willis](https://github.com/coreydwillis) |

If the Windows files are signed later, the approver will have to approve each release before it's signed. This page will then name the certificate and who issued it.

## Privacy

The [Privacy Policy](../PRIVACY.md) says what Brain Tumbler sends, to whom, and how to turn it off.
