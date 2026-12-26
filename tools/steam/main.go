// The files the port uses from the Steam version of Chrono Trigger, ready for the Vita: ux0:data/ct/resources/.
//
// The movies are made the screen's size (960x544; they are 1080p), with FFmpeg: the one beside this program, or the
// system's. Of resources.bin, 437 MB, what the port reads: the translations, the music, the sounds and the rooms' maps.
// Nothing of the Steam copy is changed.
package main

import (
	"bufio"
	"bytes"
	"compress/gzip"
	"encoding/binary"
	"errors"
	"flag"
	"fmt"
	"io"
	"os"
	"os/exec"
	"path/filepath"
	"regexp"
	"runtime"
	"sort"
	"strings"
)

const version = "1.0"

func main() {
	out := flag.String("o", "", "the folder to make (default: resources, beside this program)")
	noMovies := flag.Bool("no-movies", false, "only resources.bin")
	whole := flag.Bool("whole", false, "resources.bin as it is, all of it")
	list := flag.Bool("list", false, "list what resources.bin has, and stop")
	flag.Usage = func() {
		fmt.Fprintf(os.Stderr, "ct-steam-files %s: the Steam version's files for Chrono Trigger on the Vita\n\n"+
			"  ct-steam-files [options] [the game's folder in Steam]\n\nWithout a folder, it is looked for.\n\n", version)
		flag.PrintDefaults()
	}
	flag.Parse()
	err := run(flag.Arg(0), *out, *noMovies, *whole, *list)
	if err != nil {
		fmt.Fprintln(os.Stderr, "\nERROR:", err)
	}
	if runtime.GOOS == "windows" && !*list { // opened with a double click, the window would close at once
		fmt.Print("\nPress Enter to close.")
		bufio.NewReader(os.Stdin).ReadString('\n')
	}
	if err != nil {
		os.Exit(1)
	}
}

func run(steam, out string, noMovies, whole, list bool) error {
	steam, err := findGame(steam)
	if err != nil {
		return err
	}
	fmt.Println("Steam copy:", steam)
	a, err := openArchive(filepath.Join(steam, "resources.bin"))
	if err != nil {
		return err
	}
	defer a.f.Close()
	if list {
		for _, e := range a.entries {
			fmt.Println(e.size, e.name)
		}
		return nil
	}
	if out == "" {
		out = filepath.Join(programFolder(), "resources")
	}
	if same(out, steam) {
		return errors.New("the folder to make cannot be the Steam copy's own")
	}
	if err := os.MkdirAll(out, 0o755); err != nil {
		return err
	}
	fmt.Println("Making:    ", out)

	ffmpeg := ""
	if !noMovies { // before the long part
		if ffmpeg, err = findFFmpeg(); err != nil {
			return err
		}
	}
	fmt.Print("\nresources.bin: ")
	n, err := a.write(filepath.Join(out, "resources.bin"), whole)
	if err != nil {
		return err
	}
	fmt.Printf("%d MB of %d\n", n>>20, a.size>>20)
	if !noMovies {
		if err := movies(ffmpeg, steam, out); err != nil {
			return err
		}
	}
	fmt.Println("\nDone. Copy the resources folder to ux0:data/ct/ on the Vita.")
	return nil
}

func programFolder() string {
	exe, err := os.Executable()
	if err != nil {
		return "."
	}
	return filepath.Dir(exe)
}

func same(a, b string) bool {
	x, e1 := os.Stat(a)
	y, e2 := os.Stat(b)
	return e1 == nil && e2 == nil && os.SameFile(x, y)
}

func isFile(p string) bool {
	s, err := os.Stat(p)
	return err == nil && s.Mode().IsRegular()
}

// ---- the game's folder ----

var libraryPath = regexp.MustCompile(`"path"\s+"((?:[^"\\]|\\.)*)"`)

func findGame(given string) (string, error) {
	if given != "" {
		if strings.EqualFold(filepath.Base(given), "resources.bin") {
			given = filepath.Dir(given)
		}
		if !isFile(filepath.Join(given, "resources.bin")) {
			return "", fmt.Errorf("there is no resources.bin in %s", given)
		}
		return given, nil
	}
	home, _ := os.UserHomeDir()
	roots := []string{
		filepath.Join(home, ".steam/steam"), filepath.Join(home, ".local/share/Steam"),
		filepath.Join(home, ".var/app/com.valvesoftware.Steam/.local/share/Steam"),
		filepath.Join(home, "Library/Application Support/Steam"),
	}
	if runtime.GOOS == "windows" {
		roots = nil
		for _, v := range []string{"ProgramFiles(x86)", "ProgramFiles"} {
			if p := os.Getenv(v); p != "" {
				roots = append(roots, filepath.Join(p, "Steam"))
			}
		}
		for d := 'C'; d <= 'Z'; d++ {
			for _, p := range []string{`Steam`, `SteamLibrary`, `Games\Steam`, `Games\SteamLibrary`} {
				roots = append(roots, string(d)+`:\`+p)
			}
		}
	}
	tries := []string{programFolder(), "."}
	for _, r := range roots {
		tries = append(tries, filepath.Join(r, "steamapps", "common", "Chrono Trigger"))
		vdf, err := os.ReadFile(filepath.Join(r, "steamapps", "libraryfolders.vdf"))
		if err != nil {
			continue
		}
		for _, m := range libraryPath.FindAllStringSubmatch(string(vdf), -1) {
			tries = append(tries, filepath.Join(strings.ReplaceAll(m[1], `\\`, `\`), "steamapps", "common", "Chrono Trigger"))
		}
	}
	for _, t := range tries {
		if isFile(filepath.Join(t, "resources.bin")) {
			return t, nil
		}
	}
	return "", errors.New("no Steam copy of Chrono Trigger was found.\n" +
		"In Steam: right click on the game > Manage > Browse local files. Drag that folder onto this program,\n" +
		"or put this program in it")
}

// ---- resources.bin ----

// An archive: "ARC1", its size, and where its list is, of which each entry is a name, a place and a size. The list and
// each file are gzip behind their length (big endian). All of it is XORed with a generator started by the place.
type entry struct {
	name      string
	off, size uint32
}

type archive struct {
	f       *os.File
	size    int64
	head    [16]byte
	entries []entry
}

func mask(p []byte, place uint32) {
	v := 0x19000000 + place
	for i := range p {
		v = v*0x41C64E6D + 12345
		p[i] ^= byte(v >> 24)
	}
}

func (a *archive) block(off, size uint32) ([]byte, error) {
	if int64(off)+int64(size) > a.size {
		return nil, errors.New("resources.bin is cut short: verify the game's files in Steam")
	}
	p := make([]byte, size)
	if _, err := a.f.ReadAt(p, int64(off)); err != nil {
		return nil, err
	}
	mask(p, off)
	return p, nil
}

func openArchive(path string) (*archive, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	a := &archive{f: f}
	if s, err := f.Stat(); err == nil {
		a.size = s.Size()
	}
	bad := errors.New("resources.bin is not the Steam version's, or it is damaged")
	h, err := a.block(0, 16)
	if err != nil || string(h[:4]) != "ARC1" {
		return nil, bad
	}
	copy(a.head[:], h)
	packed, err := a.block(binary.LittleEndian.Uint32(h[8:]), binary.LittleEndian.Uint32(h[12:]))
	if err != nil {
		return nil, err
	}
	if len(packed) < 4 {
		return nil, bad
	}
	z, err := gzip.NewReader(bytes.NewReader(packed[4:]))
	if err != nil {
		return nil, bad
	}
	list, err := io.ReadAll(z)
	if err != nil || len(list) < 4 {
		return nil, bad
	}
	count := int(binary.LittleEndian.Uint32(list))
	for i := 0; i < count && 16+12*i <= len(list); i++ {
		p := list[4+12*i:]
		at := int(binary.LittleEndian.Uint32(p))
		if at >= len(list) {
			continue
		}
		end := bytes.IndexByte(list[at:], 0)
		if end < 0 {
			continue
		}
		a.entries = append(a.entries, entry{string(list[at : at+end]), binary.LittleEndian.Uint32(p[4:]), binary.LittleEndian.Uint32(p[8:])})
	}
	if len(a.entries) == 0 {
		return nil, bad
	}
	return a, nil
}

// What the port reads (steam_text.c, steam_music.c and steam_edges.c).
func used(name string) bool {
	for _, p := range []string{"Sound/BGM/", "Sound/SE/", "Game/field/BGSetTable/", "Game/field/map_bin/", "Game/field/Mapinfo/",
		"Game/field/mapext_bin/", "Game/field/ChipTable/"} {
		if strings.HasPrefix(name, p) {
			return true
		}
	}
	return strings.HasPrefix(name, "Localize/") && strings.Contains(name, "/msg/")
}

func (a *archive) write(path string, whole bool) (int64, error) {
	tmp := path + ".part"
	g, err := os.Create(tmp)
	if err != nil {
		return 0, err
	}
	defer os.Remove(tmp)
	defer g.Close()
	if whole {
		if _, err := io.Copy(g, io.NewSectionReader(a.f, 0, a.size)); err != nil {
			return 0, err
		}
		if err := g.Close(); err != nil {
			return 0, err
		}
		return a.size, os.Rename(tmp, path)
	}
	w := bufio.NewWriterSize(g, 1<<20)
	put := func(p []byte, at uint32) error {
		mask(p, at)
		_, err := w.Write(p)
		return err
	}
	if _, err := w.Write(make([]byte, 16)); err != nil { // the head, at the end
		return 0, err
	}
	at := uint32(16)
	var kept []entry
	for _, e := range a.entries {
		if !used(e.name) {
			continue
		}
		p, err := a.block(e.off, e.size)
		if err != nil {
			return 0, err
		}
		if err := put(p, at); err != nil {
			return 0, err
		}
		kept = append(kept, entry{e.name, at, e.size})
		at += e.size
	}
	sort.Slice(kept, func(i, j int) bool { return kept[i].name < kept[j].name })
	list := binary.LittleEndian.AppendUint32(nil, uint32(len(kept)))
	name := uint32(4 + 12*len(kept))
	var names []byte
	for _, e := range kept {
		list = binary.LittleEndian.AppendUint32(list, name+uint32(len(names)))
		list = binary.LittleEndian.AppendUint32(list, e.off)
		list = binary.LittleEndian.AppendUint32(list, e.size)
		names = append(append(names, e.name...), 0)
	}
	list = append(list, names...)
	var packed bytes.Buffer
	packed.Write(binary.BigEndian.AppendUint32(nil, uint32(len(list))))
	z, _ := gzip.NewWriterLevel(&packed, gzip.BestCompression)
	z.Write(list)
	z.Close()
	size := uint32(packed.Len())
	if err := put(packed.Bytes(), at); err != nil {
		return 0, err
	}
	if err := w.Flush(); err != nil {
		return 0, err
	}
	h := a.head
	total := at + size
	if int64(binary.LittleEndian.Uint32(h[4:])) == a.size {
		binary.LittleEndian.PutUint32(h[4:], total)
	}
	binary.LittleEndian.PutUint32(h[8:], at)
	binary.LittleEndian.PutUint32(h[12:], size)
	mask(h[:], 0)
	if _, err := g.WriteAt(h[:], 0); err != nil {
		return 0, err
	}
	if err := g.Close(); err != nil {
		return 0, err
	}
	return int64(total), os.Rename(tmp, path)
}

// ---- the movies ----

func findFFmpeg() (string, error) {
	name := "ffmpeg"
	if runtime.GOOS == "windows" {
		name += ".exe"
	}
	if p := filepath.Join(programFolder(), name); isFile(p) {
		return p, nil
	}
	if p, err := exec.LookPath(name); err == nil {
		return p, nil
	}
	if runtime.GOOS == "windows" {
		return "", errors.New("ffmpeg.exe is missing: it comes in the same zip. Extract the whole zip before opening this program")
	}
	return "", errors.New("FFmpeg is missing (on Ubuntu: sudo apt install ffmpeg)")
}

// An MP4 with each byte XORed with 0xFF - its place % 256.
type movieReader struct {
	r  io.Reader
	at int64
}

func (m *movieReader) Read(p []byte) (int, error) {
	n, err := m.r.Read(p)
	for i := range p[:n] {
		p[i] ^= 0xFF - byte(m.at)
		m.at++
	}
	return n, err
}

func movies(ffmpeg, steam, out string) error {
	names := []string{"001", "002", "003", "004", "005", "006", "007", "007-en", "008"}
	done := 0
	for i, name := range names {
		src := filepath.Join(steam, name+".dat")
		dst := filepath.Join(out, name+".mp4")
		fmt.Printf("movie %d of %d, %s: ", i+1, len(names), name)
		if !isFile(src) {
			fmt.Println("not in the Steam copy")
			continue
		}
		if isFile(dst) {
			fmt.Println("already made")
			done++
			continue
		}
		if err := movie(ffmpeg, src, dst); err != nil {
			return fmt.Errorf("%s: %w", name, err)
		}
		s, _ := os.Stat(dst)
		fmt.Printf("\rmovie %d of %d, %s: %d MB      \n", i+1, len(names), name, s.Size()>>20)
		done++
	}
	if done == 0 {
		return errors.New("the Steam copy has none of its movies (001.dat...): verify the game's files in Steam")
	}
	return nil
}

func movie(ffmpeg, src, dst string) error {
	f, err := os.Open(src)
	if err != nil {
		return err
	}
	defer f.Close()
	plain, small := dst+".plain.part", dst+".part"
	defer os.Remove(plain)
	defer os.Remove(small)
	g, err := os.Create(plain) // a whole file: an MP4's index may be at its end
	if err != nil {
		return err
	}
	_, err = io.CopyBuffer(struct{ io.Writer }{g}, &movieReader{r: f}, make([]byte, 1<<20))
	if e := g.Close(); err == nil {
		err = e
	}
	if err != nil {
		return err
	}
	c := exec.Command(ffmpeg, "-v", "error", "-nostdin", "-y", "-progress", "pipe:1", "-f", "mp4", "-i", plain, "-map", "0:v:0", "-map", "0:a:0?",
		"-vf", "scale=960:544:force_original_aspect_ratio=decrease:force_divisible_by=2:flags=lanczos:out_color_matrix=bt709:out_range=tv,"+
			"pad=960:544:-1:-1,setsar=1,format=yuv420p",
		"-c:v", "libx264", "-preset", "slow", "-tune", "animation", "-crf", "17", "-maxrate", "6M", "-bufsize", "6M",
		"-profile:v", "high", "-level", "3.1", "-bf", "2", "-refs", "3", "-colorspace", "bt709", "-color_primaries", "bt709", "-color_trc", "bt709",
		"-c:a", "aac", "-b:a", "256k", "-ar", "48000", "-ac", "2", "-movflags", "+faststart", "-f", "mp4", small)
	var why bytes.Buffer
	c.Stderr = &why
	progress, err := c.StdoutPipe()
	if err != nil {
		return err
	}
	if err := c.Start(); err != nil {
		return err
	}
	shown := ""
	for s := bufio.NewScanner(progress); s.Scan(); {
		if t, ok := strings.CutPrefix(s.Text(), "out_time="); ok && len(t) >= 8 && t[0] != 'N' && t[0] != '-' {
			fmt.Print(strings.Repeat("\b", len(shown)), t[3:8])
			shown = t[3:8]
		}
	}
	if err := c.Wait(); err != nil {
		return fmt.Errorf("FFmpeg failed (%v): %s", err, strings.TrimSpace(why.String()))
	}
	return os.Rename(small, dst)
}
