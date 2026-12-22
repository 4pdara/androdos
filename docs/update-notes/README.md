One plain-text file per version, `VERSION.he.txt`: the short Hebrew notes an installed
manager shows with its update offer (at most 4000 characters). The files are also inside the
manager (AndroDos.Core ReleaseHistory.cs): the list of changes that opens once after each
update and from the settings. A version without a file fails the .NET tests.
`scripts/owner/publish-update.py` signs them into the update manifest.
