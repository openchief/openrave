# Contributing to OpenRave

Thanks for wanting to help. Bug reports, ideas, docs fixes and code are all welcome.

## Reporting a bug or asking for a feature

Open an issue and pick **Bug report** or **Feature idea**. For a bug, say what you did, what happened and what you
expected, and how you built OpenRave (your system and the features you chose). A screenshot or the app's output helps
a lot.

Found a security problem, for example in rooms? Please don't open a public issue: report it privately through the
repository's **Security** tab (Report a vulnerability).

## Your first change

Issues labelled **good first issue** are small and well described: a good way in. Say on the issue that you're taking
it, so two people don't do the same work.

1. Fork the repository and make a branch named for the change.
2. Build a dev build with every feature and run the tests: `make test` ([docs/build.md](docs/build.md) has what it
   needs).
3. Make your change, then check it the way someone using the app would see it, not just that it compiles.
4. Open a pull request saying what changed for the user, and why.

## The rules

[AGENTS.md](AGENTS.md) has the rules for changing OpenRave, for people and AI agents alike. The ones that matter most:

- **Every optional part is a build feature**, left out of the app entirely when not chosen. A new optional part gets
  its own feature from its first commit; AGENTS.md lists the five places it touches.
- **Keep the change small** and fix the cause in the shared code, once.
- **Room peers and network data are untrusted.** Peers send IDs, never links or file paths, and every ID is checked
  on both sides.
- **Never write the web-video site's name** in code, comments, UI text, docs or commit messages: say "web video" or
  "the video site".
- **UI text is short, plain and specific**: say what happened and what to do next.
- **When behaviour changes, update the docs**: the README in a line, the details in [docs/features.md](docs/features.md).

Where things are: [docs/development.md](docs/development.md) has the project layout and tests, [idea.md](idea.md) the
design and roadmap.

## License

OpenRave is GPL-3.0. By contributing, you agree your contribution is published under the same license.
