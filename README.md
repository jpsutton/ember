# Ember

Ember is a Jellyfin app for the TV, made for
[couchbox](https://github.com/jpsutton/couchbox). It looks and works like
Kodi's Amber skin: a plain menu down the left side, lists with artwork and
details, and everything done with a TV remote.

![The home menu](docs/screenshots/home.jpg)

## What it does

- Finds your Jellyfin server on the network and signs you in with a code
  from your phone or with your password.
- Puts the libraries you choose on the home menu.
- Remembers every server you sign in to. Switch between them from Settings
  on the home menu.
- Live TV from a Jellyfin tuner, with a channel guide: what's on now and
  over the next hours, a preview of the channel you last watched, and
  pausing and skipping back in what you're watching.
- Shows what's new in each library: recently added, and recently aired. An
  episode that a streaming service releases early shows up when it arrives,
  not weeks later when it officially airs.
- Remembers where you stopped, skips intros, and offers the next episode
  when one ends.
- Plays music: browse by genre, artist and album, or by song, year or
  playlist, play
  or shuffle an album, an artist or the whole library, and queue more while
  it plays. Songs run into each other without a gap, and the music keeps
  playing while you browse.
- Works with the Jellyfin app on your phone: send a video or music to the
  TV, or use the phone as a remote.

## Screenshots

<table>
  <tr>
    <td><img src="docs/screenshots/submenu.jpg" alt="A library's menu"></td>
    <td><img src="docs/screenshots/list.jpg" alt="A film library"></td>
  </tr>
  <tr>
    <td>More ways to browse a library.</td>
    <td>A library, with details for the highlighted film.</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/episodes.jpg" alt="A season's episodes"></td>
    <td><img src="docs/screenshots/recently-aired.jpg" alt="Recently aired episodes"></td>
  </tr>
  <tr>
    <td>A season, showing what you've watched.</td>
    <td>Recently aired episodes from every show.</td>
  </tr>
  <tr>
    <td><img src="docs/screenshots/info.jpg" alt="A film's details"></td>
    <td><img src="docs/screenshots/player.jpg" alt="Playback"></td>
  </tr>
  <tr>
    <td>Details, cast and actions for one film.</td>
    <td>Playback. Video: the Sintel trailer, Blender Foundation, CC BY 3.0.</td>
  </tr>
</table>

## Using the remote

**Home menu.** Up and Down pick a library. OK opens it. Left shows more ways
to browse it: recently added, recently aired, in progress, genres and so on.
Left on Settings offers Switch server.

**Lists.**

- OK plays a film or episode, or opens a show.
- Info shows the details page.
- Menu, or holding OK, shows options such as "mark watched".
- Left changes the sort order and the look of the list. On a show or a
  season, it also offers Shuffle.
- Right moves to the scroll bar. There, Up and Down move a page at a time.
- Channel up and down also move a page at a time.

**Watching.**

- OK pauses.
- Left and Right skip back and forward.
- Up and Down jump between chapters.
- Menu picks audio and subtitles.
- Back stops.

When an episode ends, the next one starts after a short countdown.

**Live TV.** The guide's highlight moves across time with Left and Right
and between channels with Up and Down; digits jump to a channel number.
OK watches the channel full screen, and Back returns to the guide with it
still playing in the corner. While watching, Up and Down (or Channel up and
down) show other channels' programmes, and OK switches to the one shown.
Left and Right skip within the last few minutes, pause works too, and Menu
offers favourites and "Back to live". The Guide button on the remote opens
Live TV from anywhere.

**Music.** All music libraries share one Music entry on the home menu.
OK on it goes Library → Genre → Artist → Album → songs; with one music
library, it starts at the genres, and "All genres" lists every artist.
Left on Music offers albums, artists, songs, recently added and played,
favourites, years, playlists and Shuffle all (with several music libraries,
pick the library first). OK on a song plays its list from there. Menu on an album, artist
or playlist offers Play, Shuffle, and (while music plays) Play next and Add
to queue. The Now playing screen shows the cover and what comes next:

- OK turns the visualization on and off. Play/Pause pauses, and Left and
  Right skip within the song.
- Up and Down go to the previous and next song.
- Menu shows the queue (pick a song to jump to it), shuffle, repeat, the
  visualization, and going to the album or the artist.
- The visualization (off at first) is Kodi's Spectrum: rows of bars that
  dance to the music and turn slowly, with the song and its progress below.
  Info hides or shows the song. While it is on, Menu has Visualization
  settings: bar height and speed (Kodi's choices) and how fast it turns.
- For a Christmas song (Christmas, Xmas, Noël, jingle, sleigh and the like
  in its title or album, or a Christmas or holiday genre) snow falls over
  the whole screen, with or without the visualization (which turns red and
  green), harder the louder the music (its A-weighted level over the last
  3 seconds). The flakes are grown like real ice crystals (Reiter's model):
  fern-like and finely branched stars, many with a small lacy plate at the
  centre.
- Back goes back to browsing with the music still playing. Now playing on
  the home menu, or in a list's view options, returns to it.

**Typing.** Text fields take typing from a keyboard, or from your phone
through KDE Connect. With the remote, press Right in a field to reach
Paste, which types whatever your phone shared to the clipboard, and the
on-screen keyboard.

## Settings

Settings is at the bottom of the home menu. It covers text size, the stereo
mix and dialogue boost, streaming quality, subtitles, playing the next
episode, skipping intros, and how far Left and Right skip.

## Getting it

Ember comes with couchbox. To build it yourself, see
[CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

GPL-3.0. Ember's video player is adapted from
[Plezy](https://github.com/edde746/plezy). The music visualization follows
Kodi's [Spectrum](https://github.com/xbmc/visualization.spectrum) add-on
(GPL-2.0-or-later, Team Kodi). The fonts come from Kodi's Amber
skin; their licences are in [fonts/](fonts/).
