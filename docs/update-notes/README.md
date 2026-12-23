Three plain-text files per version, `VERSION.he.txt`, `VERSION.en.txt` and `VERSION.fr.txt`: the
short notes an installed manager shows with its update offer, in its own language (at most 4000
characters each). The same change is the same line in each. The files are also inside the manager
(AndroDos.Core ReleaseHistory.cs): the list of changes that opens once after each update and from
the settings. A version without the three files, or with another number of lines in one of them,
fails the .NET tests. `scripts/owner/publish-update.py` signs them into the update manifest:
`notes` is the Hebrew text, which is all that managers up to beta 11 read, and `notes_en` and
`notes_fr` stand beside it.
