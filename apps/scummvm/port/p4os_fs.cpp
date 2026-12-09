/*
 * P4OS - ScummVM: the card as ScummVM's filesystem.
 *
 * Plain paths ("/sdcard/scummvm/sky/sky.dsk") over the C library the
 * firmware lends (opendir, readdir, stat, fopen through StdioStream): what
 * backends/fs/posix does, without the calls the firmware's table lacks
 * (access, realpath, getcwd) and without a home folder.
 */
#define FORBIDDEN_SYMBOL_ALLOW_ALL

#include "p4os_fs.h"

#include "backends/fs/stdiostream.h"
#include "common/algorithm.h"

#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

P4FSNode::P4FSNode(const Common::String &path) : _path(path), _isDir(false), _isValid(false) {
	// no trailing slash but on the root
	while (_path.size() > 1 && _path.lastChar() == '/')
		_path.deleteLastChar();
	if (_path.empty())
		_path = "/";
	const char *s = strrchr(_path.c_str(), '/');
	_name = s ? Common::String(s + 1) : _path;
	if (_name.empty())
		_name = "/";
	setFlags();
}

void P4FSNode::setFlags() {
	struct stat st;
	_isValid = stat(_path.c_str(), &st) == 0;
	_isDir = _isValid && S_ISDIR(st.st_mode);
	// the root and the card's mount point answer stat() badly on some FATFS
	// versions: take them as folders
	if (!_isValid && (_path == "/" || _path == "/sdcard")) {
		_isValid = true;
		_isDir = true;
	}
}

AbstractFSNode *P4FSNode::getChild(const Common::String &n) const {
	Common::String p = _path;
	if (p.lastChar() != '/')
		p += '/';
	p += n;
	return new P4FSNode(p);
}

bool P4FSNode::getChildren(AbstractFSList &list, ListMode mode, bool hidden) const {
	DIR *d = opendir(_path.c_str());
	if (!d)
		return false;
	struct dirent *e;
	while ((e = readdir(d)) != nullptr) {
		const char *n = e->d_name;
		if (!strcmp(n, ".") || !strcmp(n, ".."))
			continue;
		// macOS leaves ._name files on cards it wrote to: never a game file
		if (n[0] == '.' && (!hidden || n[1] == '_'))
			continue;
		P4FSNode *c = static_cast<P4FSNode *>(getChild(n));
		if (!c->_isValid || (mode == Common::FSNode::kListFilesOnly && c->_isDir) ||
		    (mode == Common::FSNode::kListDirectoriesOnly && !c->_isDir)) {
			delete c;
			continue;
		}
		list.push_back(c);
	}
	closedir(d);
	return true;
}

AbstractFSNode *P4FSNode::getParent() const {
	if (_path == "/")
		return nullptr;
	const char *s = _path.c_str();
	const char *last = strrchr(s, '/');
	if (!last || last == s)
		return new P4FSNode("/");
	return new P4FSNode(Common::String(s, last));
}

Common::SeekableReadStream *P4FSNode::createReadStream() {
	StdioStream *s = StdioStream::makeFromPath(_path, StdioStream::WriteMode_Read);
	// FATFS reads whole sectors: a buffer of a few of them saves the many
	// small reads the engines make
	if (s)
		s->setBufferSize(8192);
	return s;
}

Common::SeekableWriteStream *P4FSNode::createWriteStream(bool atomic) {
	return StdioStream::makeFromPath(_path, atomic ? StdioStream::WriteMode_WriteAtomic : StdioStream::WriteMode_Write);
}

bool P4FSNode::createDirectory() {
	if (mkdir(_path.c_str(), 0755) == 0) {
		setFlags();
		return _isValid && _isDir;
	}
	setFlags();
	return _isDir;
}

AbstractFSNode *P4FSFactory::makeRootFileNode() const {
	return new P4FSNode("/");
}

AbstractFSNode *P4FSFactory::makeCurrentDirectoryFileNode() const {
	return new P4FSNode(_cwd);
}

AbstractFSNode *P4FSFactory::makeFileNodePath(const Common::String &path) const {
	if (path.empty() || path[0] != '/') {
		Common::String p = _cwd;
		if (!path.empty() && path != ".") {
			p += '/';
			p += path;
		}
		return new P4FSNode(p);
	}
	return new P4FSNode(path);
}
