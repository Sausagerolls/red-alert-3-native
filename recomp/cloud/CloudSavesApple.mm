// The iCloud side of save syncing on iPhone, iPad and Mac. The rules are in CloudSaves.h.
#include "CloudSaves.h"
#include "cloud.h"

#import <Foundation/Foundation.h>
#include <TargetConditionals.h>
#if TARGET_OS_IPHONE
#import <UIKit/UIKit.h>
#endif

#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>

static std::mutex s_mutex;
static std::map<std::string, std::unique_ptr<CloudSaveSync>> s_profiles;
static dispatch_source_t s_timer;
static NSString *s_saves, *s_title;

// The app's iCloud folder, or nil when iCloud is off, signed out or not set up for this app.
static NSURL *cloudDocuments()
{
	const char *override = getenv("RA3_CLOUD_FOLDER"); // for tests: any folder
	if (override != nullptr)
		return [NSURL fileURLWithPath:@(override)];
	NSString *container = [NSBundle.mainBundle objectForInfoDictionaryKey:@"RA3CloudContainer"];
	if (container.length == 0)
		return nil;
	NSFileManager *files = NSFileManager.defaultManager;
#if TARGET_OS_IPHONE
	if (files.ubiquityIdentityToken == nil)
		return nil;
	return [[files URLForUbiquityContainerIdentifier:container] URLByAppendingPathComponent:@"Documents"];
#else
	// The Mac app is not sandboxed and reads the folder directly, so it needs no provisioning
	// profile. macOS creates the folder once the iPhone or iPad app has used iCloud.
	NSString *name = [container stringByReplacingOccurrencesOfString:@"." withString:@"~"];
	NSURL *root = [[files.homeDirectoryForCurrentUser URLByAppendingPathComponent:@"Library/Mobile Documents"]
		URLByAppendingPathComponent:name];
	return [files fileExistsAtPath:root.path] ? [root URLByAppendingPathComponent:@"Documents"] : nil;
#endif
}

static bool isDownloaded(const std::filesystem::path &path)
{
	NSURL *url = [NSURL fileURLWithPath:@(path.c_str())];
	NSString *status = nil;
	[url getResourceValue:&status forKey:NSURLUbiquitousItemDownloadingStatusKey error:nil];
	if (status == nil && [NSFileManager.defaultManager fileExistsAtPath:url.path])
		return true;
	if ([status isEqualToString:NSURLUbiquitousItemDownloadingStatusCurrent])
		return true;
	[NSFileManager.defaultManager startDownloadingUbiquitousItemAtURL:url error:nil];
	return false;
}

// Two devices uploading one name at the same moment leaves a hidden conflict version. Give each
// its own file; the next pass hands them to every device.
static void keepConflictVersions(NSURL *folder)
{
	NSFileManager *files = NSFileManager.defaultManager;
	for (NSURL *url in [files contentsOfDirectoryAtURL:folder includingPropertiesForKeys:nil options:0 error:nil]) {
		if (!CloudSaves_IsSave(url.lastPathComponent.UTF8String))
			continue;
		for (NSFileVersion *version in [NSFileVersion unresolvedConflictVersionsOfItemAtURL:url]) {
			NSURL *copy = nil;
			for (int i = 1; copy == nil || [files fileExistsAtPath:copy.path]; ++i)
				copy = [folder URLByAppendingPathComponent:[NSString stringWithFormat:@"%@ (other device %d).%@",
					url.lastPathComponent.stringByDeletingPathExtension, i, url.pathExtension]];
			if ([version replaceItemAtURL:copy options:0 error:nil])
				version.resolved = YES;
		}
	}
}

static void syncOnce(bool final)
{
	std::lock_guard<std::mutex> lock(s_mutex);
	@autoreleasepool {
		NSURL *cloud = s_saves ? cloudDocuments() : nil;
		if (cloud == nil)
			return;
		// Red Alert 3 uses the folder itself, any other game a folder in it: they cannot open each other's saves.
		if (![s_title isEqualToString:@"Red Alert 3"]) {
			cloud = [cloud URLByAppendingPathComponent:s_title];
			[NSFileManager.defaultManager createDirectoryAtURL:cloud withIntermediateDirectories:YES attributes:nil error:nil];
		}
		static bool told;
		if (!told)
			fprintf(stderr, "[cloud] syncing saved games with %s\n", cloud.fileSystemRepresentation);
		told = true;
		keepConflictVersions(cloud);
		// Only profiles that exist on this device: the game cannot open the saves of any other.
		NSFileManager *files = NSFileManager.defaultManager;
		NSString *profiles = [NSString stringWithFormat:@"%@/AppData/%@/Profiles", s_saves, s_title];
		NSString *states = [s_saves stringByAppendingPathComponent:@"CloudSaves"];
		[files createDirectoryAtPath:states withIntermediateDirectories:YES attributes:nil error:nil];
		for (NSString *name in [files contentsOfDirectoryAtPath:profiles error:nil]) {
			BOOL folder = NO;
			if ([name hasPrefix:@"."] || ![files fileExistsAtPath:[profiles stringByAppendingPathComponent:name] isDirectory:&folder] || !folder)
				continue;
			const std::string prefix = CloudSaves_Prefix(name.precomposedStringWithCanonicalMapping.UTF8String);
			auto &sync = s_profiles[prefix];
			if (!sync) {
				NSString *local = [NSString stringWithFormat:@"%@/Documents/%@/Profiles/%@/SaveGames", s_saves, s_title, name];
				NSString *state = [states stringByAppendingPathComponent:[@(prefix.c_str()) stringByAppendingString:@".state"]];
				sync = std::make_unique<CloudSaveSync>(local.fileSystemRepresentation, cloud.fileSystemRepresentation, state.fileSystemRepresentation, prefix);
				sync->isReady = isDownloaded;
			}
			try {
				const int changes = sync->sync(final);
				if (changes > 0)
					fprintf(stderr, "[cloud] %d saved game(s) updated\n", changes);
			} catch (const std::exception &error) {
				fprintf(stderr, "[cloud] %s\n", error.what());
			}
		}
	}
}

void cloud_start(const char *saves, const char *title)
{
	{
		std::lock_guard<std::mutex> lock(s_mutex);
		if (s_saves != nil)
			return;
		s_saves = @(saves);
		s_title = @(title);
	}
	dispatch_queue_t queue = dispatch_queue_create("cloud-saves", dispatch_queue_attr_make_with_qos_class(
		DISPATCH_QUEUE_SERIAL, QOS_CLASS_UTILITY, 0));
	s_timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, queue);
	dispatch_source_set_timer(s_timer, DISPATCH_TIME_NOW, 15 * NSEC_PER_SEC, 2 * NSEC_PER_SEC);
	dispatch_source_set_event_handler(s_timer, ^{ syncOnce(false); });
	dispatch_resume(s_timer);
}

void cloud_sync_now(void)
{
#if TARGET_OS_IPHONE
	// The system suspends the app soon after this returns; ask for time to finish the copy.
	UIApplication *app = UIApplication.sharedApplication;
	__block UIBackgroundTaskIdentifier task = [app beginBackgroundTaskWithExpirationHandler:^{
		[app endBackgroundTask:task];
		task = UIBackgroundTaskInvalid;
	}];
	dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
		syncOnce(true);
		dispatch_async(dispatch_get_main_queue(), ^{
			if (task != UIBackgroundTaskInvalid)
				[app endBackgroundTask:task];
			task = UIBackgroundTaskInvalid;
		});
	});
#else
	syncOnce(true);
#endif
}
