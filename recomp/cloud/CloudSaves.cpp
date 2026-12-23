#include "CloudSaves.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <strings.h>
#include <vector>

namespace fs = std::filesystem;

static bool endsWith(const std::string &name, const char *end)
{
	const size_t n = strlen(end);
	return name.size() > n && strcasecmp(name.c_str() + name.size() - n, end) == 0;
}

bool CloudSaves_IsSave(const std::string &name)
{
	if (name.empty() || name[0] == '.')
		return false;
	for (const char *end : {".RA3Campaign", ".RA3CampaignMP", ".RA3Autosave", ".RA3Skirmish"})
		if (endsWith(name, end))
			return true;
	return false;
}

std::string CloudSaves_Prefix(const std::string &profile)
{
	std::string out;
	for (char c : profile)
		out += c == '~' ? "%7E" : c == '%' ? "%25" : std::string(1, c);
	return out + "~";
}

// Written beside the target and renamed, so neither the game nor iCloud sees half a file.
static bool copyWhole(const fs::path &from, const fs::path &to)
{
	std::error_code error;
	const fs::path temp = to.parent_path() / ("." + to.filename().string() + ".part");
	fs::copy_file(from, temp, fs::copy_options::overwrite_existing, error);
	if (!error)
		fs::rename(temp, to, error);
	if (error) {
		fprintf(stderr, "WARNING: cloud saves: could not write %s: %s\n", to.c_str(), error.message().c_str());
		std::error_code ignored;
		fs::remove(temp, ignored);
		return false;
	}
	return true;
}

CloudSaveSync::CloudSaveSync(fs::path local, fs::path cloud, fs::path state, std::string prefix)
	: m_local(std::move(local)), m_cloud(std::move(cloud)), m_state(std::move(state)), m_prefix(std::move(prefix))
{
	readState();
}

std::string CloudSaveSync::hashOf(const fs::path &file)
{
	std::error_code error;
	const auto time = fs::last_write_time(file, error);
	const auto size = error ? 0 : fs::file_size(file, error);
	if (error || size == 0)
		return "";
	auto &cached = m_cache[file.string()];
	if (!cached.hash.empty() && cached.time == time && cached.size == size)
		return cached.hash;

	std::ifstream in(file, std::ios::binary);
	std::uint64_t hash = 14695981039346656037ull; // FNV-1a
	std::uintmax_t total = 0;
	std::vector<char> buffer(1 << 16);
	while (in.read(buffer.data(), (std::streamsize)buffer.size()) || in.gcount() > 0) {
		for (std::streamsize i = 0; i < in.gcount(); ++i)
			hash = (hash ^ (unsigned char)buffer[i]) * 1099511628211ull;
		total += (std::uintmax_t)in.gcount();
	}
	if (total != size)
		return "";
	char text[48];
	snprintf(text, sizeof(text), "%016llx-%llu", (unsigned long long)hash, (unsigned long long)size);
	cached = {time, size, text};
	return text;
}

CloudSaveSync::Listing CloudSaveSync::list(const fs::path &dir, bool isCloud, bool final)
{
	Listing result;
	std::error_code error;
	if (isCloud)
		m_deleted.clear();
	for (const auto &entry : fs::directory_iterator(dir, error)) {
		std::string name = entry.path().filename().string();
		if (isCloud) {
			// Older iOS versions show a file that is not downloaded as ".name.icloud".
			const bool waiting = name.size() > 8 && name[0] == '.' && name.compare(name.size() - 7, 7, ".icloud") == 0;
			if (waiting)
				name = name.substr(1, name.size() - 8);
			if (name.compare(0, m_prefix.size(), m_prefix) != 0)
				continue; // another profile's
			name = name.substr(m_prefix.size());
			static const std::string mark = ".deleted";
			if (name.size() > mark.size() && name.compare(name.size() - mark.size(), mark.size(), mark) == 0) {
				m_deleted.insert(name.substr(0, name.size() - mark.size()));
				continue;
			}
			if (waiting) {
				if (CloudSaves_IsSave(name)) {
					if (isReady) isReady(cloudFile(name));
					result[name] = "";
				}
				continue;
			}
		}
		if (!CloudSaves_IsSave(name))
			continue;
		if (isCloud && isReady && !isReady(entry.path())) {
			result[name] = "";
			continue;
		}
		std::error_code timeError;
		const auto age = fs::file_time_type::clock::now() - fs::last_write_time(entry.path(), timeError);
		const bool settling = !isCloud && !final && age < std::chrono::seconds(3);
		result[name] = settling ? "" : hashOf(entry.path());
	}
	return result;
}

std::string CloudSaveSync::freeName(const std::string &name, const Listing &a, const Listing &b) const
{
	const size_t dot = name.rfind('.');
	for (int i = 2; i < 10000; ++i) {
		const std::string next = name.substr(0, dot) + " (" + std::to_string(i) + ")" + name.substr(dot);
		if (!a.count(next) && !b.count(next) && !m_base.count(next))
			return next;
	}
	return "";
}

int CloudSaveSync::sync(bool final)
{
	std::error_code error;
	fs::create_directories(m_cloud, error);
	if (error) {
		fprintf(stderr, "WARNING: cloud saves: %s\n", error.message().c_str());
		return 0;
	}
	// No SaveGames folder at all means a fresh or reset install, not that every save was deleted.
	if (!fs::is_directory(m_local, error)) {
		m_base.clear();
		fs::create_directories(m_local, error);
	}

	Listing local = list(m_local, false, final), cloud = list(m_cloud, true, final);
	std::set<std::string> names;
	for (const auto &item : local) names.insert(item.first);
	for (const auto &item : cloud) names.insert(item.first);
	for (const auto &item : m_base) names.insert(item.first);

	auto deletedMark = [&](const std::string &name, const std::string &hash) {
		return cloudFile(name + "." + hash + ".deleted");
	};
	int changes = 0;
	for (const std::string &name : names) {
		const bool hasLocal = local.count(name) != 0, hasCloud = cloud.count(name) != 0;
		const std::string here = hasLocal ? local[name] : "", there = hasCloud ? cloud[name] : "";
		if ((hasLocal && here.empty()) || (hasCloud && there.empty()))
			continue; // still being written or downloaded
		const std::string base = m_base.count(name) ? m_base[name] : "";

		// Deleted on another device: this exact version goes, here and in the cloud.
		if (!here.empty() && m_deleted.count(name + "." + here)) {
			if (base == here) {
				if (hasCloud && there == here && fs::remove(cloudFile(name), error)) ++changes;
				if (fs::remove(m_local / name, error)) ++changes;
				m_base.erase(name);
				continue;
			}
			// Never synced under this name since: the player put it back, so the record is out of date.
			fs::remove(deletedMark(name, here), error);
		} else if (!hasLocal && hasCloud && m_deleted.count(name + "." + there)) {
			if (fs::remove(cloudFile(name), error)) ++changes;
			m_base.erase(name);
			continue;
		}

		if (!hasLocal && !hasCloud) {
			m_base.erase(name);
		} else if (here == there) {
			m_base[name] = here;
		} else if (hasLocal && !hasCloud) {
			if (copyWhole(m_local / name, cloudFile(name))) { m_base[name] = here; ++changes; }
		} else if (hasCloud && !hasLocal) {
			if (base == there) { // the player deleted it here
				std::ofstream mark(deletedMark(name, there));
				mark << "deleted\n";
				mark.close();
				if (mark && fs::remove(cloudFile(name), error)) { m_base.erase(name); ++changes; }
			} else if (copyWhole(cloudFile(name), m_local / name)) {
				m_base[name] = there; ++changes;
			}
		} else if (base == here) {
			if (copyWhole(cloudFile(name), m_local / name)) { m_base[name] = there; ++changes; }
		} else if (base == there) {
			if (copyWhole(m_local / name, cloudFile(name))) { m_base[name] = here; ++changes; }
		} else {
			// Two different saves with one name: this device's save gets a number.
			const std::string moved = freeName(name, local, cloud);
			if (moved.empty() || !copyWhole(m_local / name, m_local / moved))
				continue;
			local[moved] = here;
			++changes;
			if (copyWhole(m_local / moved, cloudFile(moved))) m_base[moved] = here;
			if (copyWhole(cloudFile(name), m_local / name)) m_base[name] = there;
		}
	}
	writeState();
	return changes;
}

void CloudSaveSync::readState()
{
	std::ifstream in(m_state);
	std::string hash, name;
	while (in >> hash && std::getline(in >> std::ws, name))
		m_base[name] = hash;
}

void CloudSaveSync::writeState() const
{
	const fs::path temp = m_state.string() + ".part";
	std::ofstream out(temp);
	for (const auto &item : m_base)
		out << item.second << ' ' << item.first << '\n';
	out.close();
	std::error_code error;
	if (out)
		fs::rename(temp, m_state, error);
}
