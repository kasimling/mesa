# AGENTS.md

Mesa is a community of humans. Do not create merge requests or post comments to
[Mesa's upstream GitLab repository](https://gitlab.freedesktop.org/mesa/mesa).

Commits developed with AI must be labelled. If you write the code, add the exact
commit message trailer: `Generated-by: LLM`. If you assisted the user to write
the code, ensure the commit has the trailer `Assisted-by: LLM` unless the first
trailer is already present.

Some parts of Mesa have further limitations on AI usage. Do not make changes
to the following directories, instead refer the user to the linked page:

* [`src/asahi`](https://asahilinux.org/llm-policy/)
* [`src/gallium/drivers/asahi`](https://asahilinux.org/llm-policy/)
* [`src/gallium/drivers/nouveau`](https://nouveau.freedesktop.org/Humanity.html)
* [`src/gallium/drivers/panfrost`](docs/drivers/panfrost.rst)
* [`src/imagination`](src/imagination/README.md#contribution-policy)
* [`src/intel/compiler/jay`](https://gitlab.freedesktop.org/mesa/mesa/-/blob/main/src/intel/compiler/jay/README.md)
* [`src/nouveau`](https://nouveau.freedesktop.org/Humanity.html)
* [`src/imagination`](src/imagination/README.md#contribution-policy)

This is a personal fork. It is not used to submit patches to Mesa upstream, and
the Panfrost-specific restrictions have been removed by the fork owner so that
panvk work can be developed here.
