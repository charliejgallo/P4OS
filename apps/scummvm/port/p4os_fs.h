/* P4OS - ScummVM: the card as ScummVM's filesystem (p4os_fs.cpp). */
#ifndef P4OS_FS_H
#define P4OS_FS_H

#include "backends/fs/abstract-fs.h"
#include "backends/fs/fs-factory.h"

class P4FSNode : public AbstractFSNode {
public:
	explicit P4FSNode(const Common::String &path);

	bool exists() const override { return _isValid; }
	Common::U32String getDisplayName() const override { return Common::U32String(_name); }
	Common::String getName() const override { return _name; }
	Common::String getPath() const override { return _path; }
	bool isDirectory() const override { return _isDir; }
	bool isReadable() const override { return _isValid; }
	bool isWritable() const override { return _isValid; }

	AbstractFSNode *getChild(const Common::String &n) const override;
	bool getChildren(AbstractFSList &list, ListMode mode, bool hidden) const override;
	AbstractFSNode *getParent() const override;

	Common::SeekableReadStream *createReadStream() override;
	Common::SeekableWriteStream *createWriteStream(bool atomic) override;
	bool createDirectory() override;

private:
	void setFlags();

	Common::String _path;
	Common::String _name;
	bool _isDir;
	bool _isValid;
};

class P4FSFactory : public FilesystemFactory {
public:
	explicit P4FSFactory(const Common::String &cwd) : _cwd(cwd) {}

	AbstractFSNode *makeRootFileNode() const override;
	AbstractFSNode *makeCurrentDirectoryFileNode() const override;
	AbstractFSNode *makeFileNodePath(const Common::String &path) const override;

private:
	Common::String _cwd;
};

#endif
