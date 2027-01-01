# The store with plugins from other people

Plugins and themes made by people are in the repository [Bloby22/frostpane-store](https://github.com/Bloby22/frostpane-store). Frostpane shows them in its window under the heading **From other people**, and themes on the **Settings** page.

## How it works

1. The author sends a pull request to the repository with the folder `plugins/<id>/` or the file `themes/<id>.json`.
2. GitHub checks it by itself and, once it is accepted, builds `index.json`: a list of the plugins, their permissions, and the SHA-256 hash of every file.
3. Frostpane downloads `index.json` when the user opens the window, at most once every 10 minutes. It downloads a plugin only when the user clicks it, so that the description and the code can be read before installing.
4. When the author has a new version, **Update** appears next to the plugin. Nothing changes without a click.

## Security

- Everything is downloaded over HTTPS and only from this repository. Frostpane sends nothing about the user.
- A file that does not match the hash in the list is not used. Neither is a plugin that wants other permissions than the list says.
- Only `.lua`, `.json`, `.md`, `.png`, and `.jpg` files are let through, 5 MB at most in total.
- A plugin from the store cannot replace a plugin that is part of the program.
- The hash does not say that a plugin is harmless. That is decided by whoever accepts the pull request, so always read the code first.

## Trying it before publishing

When the `FROSTPANE_STORE` variable holds the path to the folder of the repository, Frostpane reads that folder instead of GitHub.
