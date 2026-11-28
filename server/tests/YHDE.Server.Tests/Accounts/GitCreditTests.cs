using Dapper;
using FluentAssertions;
using Microsoft.Extensions.Logging.Abstractions;
using YHDE.Server.Accounts;

namespace YHDE.Server.Tests.Accounts;

// Credit in GitHub snapshots (github_snapshots.md §4).
public sealed class GitIdentityTests
{
    [Fact]
    public void Only_GitHub_accounts_that_allowed_it_can_be_credited()
    {
        var id = Guid.NewGuid();
        new GitIdentity(id, "Maya", "1001", "maya-dev", true).CanCredit.Should().BeTrue();
        new GitIdentity(id, "Maya", "1001", "maya-dev", false).CanCredit.Should().BeFalse("she has not allowed it");
        new GitIdentity(id, "Kim", "", "", true).CanCredit.Should().BeFalse("no GitHub account is linked");
        new GitIdentity(id, "Lee", "1002", "", true).CanCredit.Should().BeFalse("without the username there is no no-reply address");
    }

    [Fact]
    public void The_address_is_GitHubs_no_reply_one()
    {
        new GitIdentity(Guid.NewGuid(), "Maya", "1001", "maya-dev", true).Email.Should().Be("1001+maya-dev@users.noreply.github.com");
    }
}

public sealed class GitCreditStoreTests
{
    private static readonly Guid Project = Guid.Parse("ffffffff-0000-0000-0000-000000000001");

    [Fact]
    public async Task Credit_needs_GitHub_and_a_yes_for_that_project()
    {
        if (TestDatabase.Open() is not { } db) return;
        var store = new AccountStore(db);
        var accounts = new AccountService(store, new TestMail(), NullLogger<AccountService>.Instance);
        await using (var conn = await db.OpenAsync())
        {
            await conn.ExecuteAsync("INSERT INTO projects (project_id, name) VALUES (@Project, 'Credit test') ON CONFLICT DO NOTHING", new { Project });
        }

        var githubId = "gh-" + Guid.NewGuid();
        var maya = await accounts.CompleteProviderAsync(new ProviderProfile("github", githubId, $"t{Guid.NewGuid():N}@example.com", "Maya", "maya-dev"), null, default);
        var who = await store.GitIdentitiesAsync(Project, [maya.Id], default);
        who[maya.Id].GitHubLogin.Should().Be("maya-dev");
        who[maya.Id].CanCredit.Should().BeFalse("off until she turns it on");

        await store.SetGitCreditAsync(Project, maya.Id, true, default);
        (await store.GitIdentitiesAsync(Project, [maya.Id], default))[maya.Id].CanCredit.Should().BeTrue();
        (await store.GitIdentitiesAsync(Guid.NewGuid(), [maya.Id], default))[maya.Id].Allowed.Should().BeFalse("a yes is for one project");

        // A renamed GitHub account: the next sign-in keeps the new username.
        await accounts.CompleteProviderAsync(new ProviderProfile("github", githubId, null, "Maya", "maya-renamed"), null, default);
        (await store.GitIdentitiesAsync(Project, [maya.Id], default))[maya.Id].GitHubLogin.Should().Be("maya-renamed");

        await store.SetGitCreditAsync(Project, maya.Id, false, default);
        (await store.GitIdentitiesAsync(Project, [maya.Id], default))[maya.Id].CanCredit.Should().BeFalse();
    }
}
