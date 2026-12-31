# jump3r 1.0.5

`jump3r-1.0.5.jar` turns the phone's audio into MP3, because Android has no MP3 encoder of its own. It is
[LAME](https://lame.sourceforge.io) in Java, licensed under the **GNU Lesser General Public License, version 2.1 or
later** ([LGPL-2.1.txt](LGPL-2.1.txt)).

- Unchanged from Maven Central, `de.sciss:jump3r:1.0.5`. The source code is
  [there](https://repo1.maven.org/maven2/de/sciss/jump3r/1.0.5/) as `jump3r-1.0.5-sources.jar`, too.
- `bauen.sh` leaves out the classes that need `javax.sound`. To use your own version, replace the file and build
  the app again.
