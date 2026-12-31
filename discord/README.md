# Discord

Shows on your Discord profile that Frostpane is running, which theme you have, and which plugins are enabled.

## Turning it on

Discord needs to know what the application is called. You only need to do this once:

1. At [discord.com/developers/applications](https://discord.com/developers/applications), choose **New Application** and name it `Frostpane`. This is the name other people will see.
2. Upload the Frostpane logo as the icon.
3. Copy the **Application ID** (a long number) into the file `discord/app_id.txt` and build the project.
4. In Frostpane, open **Settings** and turn on **Show on Discord**.

The Application ID is not secret. The **Client Secret** and a bot token do not belong here; Frostpane does not need them.

## How it works

`rpc.cpp` only talks to Discord on this computer, through the pipe `\\.\pipe\discord-ipc-0`. When Discord is not running, it retries every 15 seconds. After Frostpane is closed, the information disappears from your profile.

Discord only shows it if you have activity sharing turned on in its settings.
