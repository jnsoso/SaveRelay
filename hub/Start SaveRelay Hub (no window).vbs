Rem Starts the SaveRelay Hub with no window. Open http://localhost:8642 to see it.
Set sh = CreateObject("WScript.Shell")
Set fs = CreateObject("Scripting.FileSystemObject")
here = fs.GetParentFolderName(WScript.ScriptFullName)
sh.CurrentDirectory = here
sh.Run "pythonw """ & here & "\saverelay_hub.py""", 0, False
