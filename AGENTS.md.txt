hello! I would like to create a client mod for 1.21.11 it will be used in single player only, however I do want to test it on a test servers. You should never use custom packets. You should be using existing packets only the game already has. You should not send actions between ticks or the end of the ticks, all actions must be sent at the start of a gametick.
The client is made fully in c++ with the menu being imgui and injection handled by minhook. Any modules are implemented via JNI/JVMTI with a consistent logic that will not break.
DO NOT assume this is going to be updated. If I say a specific version like fabric 1.21.11 you do not need to care if it breaks on next update, we are not going to be updating.

features included will be

esp
seeing through blocks optional
free cam for content
auto totem  to improve laggy pcs
auto detect for helping players find stuff that are lost.
 username hider to hide usernames if they are streaming to prevetn stream sniping.
afk farm it farm o servers that allow it since afking is allowed on the server.