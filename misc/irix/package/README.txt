Star Trek Voyager: Elite Force for SGI IRIX
BETA: Holomatch and the campaign
===========================================

This is the program only.  You need your own copy of the game for its files.

It's a beta.  The start of the campaign and Holomatch have been played on one
machine, but nobody has played the whole campaign with it yet.  Save often.

What you need
-------------
- IRIX 6.5 and an R5000, R8000, R10000 or later processor (MIPS IV)
- graphics with OpenGL
- the C++ libraries of IRIX for the campaign: c++_eoe.sw.lib
- pak0.pk3 to pak3.pk3 from the "BaseEF" folder of Elite Force, version 1.2.  The
  version that GOG sells has them all.

It has only been tested on an Octane with two 400 MHz R12000 processors, V12
graphics and IRIX 6.5.30.

Installing the game's files
---------------------------
On IRIX the folder has to be called baseEF, with a small b.  As root, for everyone:

    cp pak[0-3].pk3 /usr/local/games/eliteforce/baseEF
    chmod 644 /usr/local/games/eliteforce/baseEF/*.pk3

Or only for you, in .eliteforce/baseEF in your home folder.  If they are somewhere
else, start the game once in a terminal with EF set to the folder that has "baseEF"
in it.  It remembers that.  In csh or tcsh:

    env EF=/where/they/are /usr/local/bin/voyager

playermaps.pk3, with five more Holomatch maps, can go in the same place.

Playing
-------
Choose Find > Games on the Toolchest, and open Elite_Force for the campaign or
Elite_Force_Holomatch.  If their icons look like any other program, log out and in
again.  Or in a terminal:

    /usr/local/bin/voyager
    /usr/local/bin/holomatch

The first time they open a 640x480 window.  For the whole screen:

    /usr/local/bin/voyager +set r_fullscreen 1

The game remembers this.  If the monitor shows nothing, start it with
+set r_videoSwitch 0.

With two or more processors, the first start turns on r_smp and s_mixThread, which
draw and mix sound on another one.

Your settings and saved games are in .eliteforce/baseEF in your home folder.  Saved
games from the PC version can't be used.  What the last run said is in
.eliteforce/voyager.log or .eliteforce/holomatch.log, and the one before in the same
name with .old after it.

Running a Holomatch server
--------------------------
holomatchded is a server for others to join, without graphics or sound.  Start it in
a terminal with a map:

    /usr/local/bin/holomatchded +map hm_voy1

Type status to see who is playing, and quit to stop it.  To join from the game on
another machine, open the console with the ~ key and type /connect and the server's
address.

Removing it
-----------
    versions remove eliteforce

This leaves the game's files that you copied, your settings and your saved games.

Source code and licences
------------------------
Free of charge, and not for sale or any commercial use.  There is no warranty.

- the engine: GNU General Public License, version 2.  See COPYING.txt.
- the game code from Raven Software: their own agreement, RAVEN-LICENSE.txt
- libraries and other parts: NOTICES.txt

The source code, with more about settings and problems:

    https://github.com/mzryz/elite-force-irix

This is an unofficial port by fans.  It is not made, supported or approved by Raven
Software, Activision, Paramount, id Software, SGI or the projects it is based on.
Star Trek and related marks belong to their owners.
