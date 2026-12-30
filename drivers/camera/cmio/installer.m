/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * "Surface Camera.app": asks the system to take the camera extension inside this app, or with "off" to remove it, and prints the answer.
 * After Guoguang's cmio/installer.m (eaa3489, BSD-2-Clause-Patent). It has to be started from /Applications.
 */
#import <AppKit/AppKit.h>
#import <SystemExtensions/SystemExtensions.h>

static NSString *const kExtension = @"org.surfacedarwin.camera.extension";

@interface Asker : NSObject <OSSystemExtensionRequestDelegate>
@end

@implementation Asker
- (OSSystemExtensionReplacementAction)request:(OSSystemExtensionRequest *)r actionForReplacingExtension:(OSSystemExtensionProperties *)old
                                withExtension:(OSSystemExtensionProperties *)new
{
    (void)r;
    printf("replaces %s by %s\n", old.bundleVersion.UTF8String, new.bundleVersion.UTF8String);
    return OSSystemExtensionReplacementActionReplace;
}
- (void)requestNeedsUserApproval:(OSSystemExtensionRequest *)r
{
    (void)r;
    printf("waits for the user: System Settings, General, Login Items & Extensions, Camera Extensions\n");
    fflush(stdout);
    [NSWorkspace.sharedWorkspace openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.LoginItems-Settings.extension"]];
}
- (void)request:(OSSystemExtensionRequest *)r didFinishWithResult:(OSSystemExtensionRequestResult)result
{
    (void)r;
    printf("PASS: %s\n", result == OSSystemExtensionRequestCompleted ? "done" : "done after a restart");
    exit(0);
}
- (void)request:(OSSystemExtensionRequest *)r didFailWithError:(NSError *)error
{
    (void)r;
    printf("FAILED: %s %ld, %s\n", error.domain.UTF8String, (long)error.code, error.localizedDescription.UTF8String);
    exit(1);
}
@end

int main(int argc, const char **argv)
{
    @autoreleasepool {
        const BOOL off = argc > 1 && !strcmp(argv[1], "off");
        Asker *asker = [Asker new];
        OSSystemExtensionRequest *request = off
            ? [OSSystemExtensionRequest deactivationRequestForExtension:kExtension queue:dispatch_get_main_queue()]
            : [OSSystemExtensionRequest activationRequestForExtension:kExtension queue:dispatch_get_main_queue()];
        request.delegate = asker;
        [OSSystemExtensionManager.sharedManager submitRequest:request];
        [NSRunLoop.mainRunLoop runUntilDate:[NSDate dateWithTimeIntervalSinceNow:300]];
        printf("no answer in five minutes\n");
    }
    return 2;
}
