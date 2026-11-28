using Dapper;
using YHDE.Server.Persistence;

namespace YHDE.Server.Projects;

// Who changed a project since a point of its log, and how much
// (github_snapshots.md §4): the people a GitHub snapshot can credit.
public sealed class ProjectChanges(Database db)
{
    public sealed record Person(Guid UserId, long Changes, int Files, long LastSeq);
    public sealed record Result(long Head, Person[] People);

    public async Task<Result> SinceAsync(Guid branchId, long since, CancellationToken ct)
    {
        await using var conn = await db.OpenAsync(ct);
        var rows = (await conn.QueryAsync<(Guid actor_id, long changes, int files, long last_seq)>(new CommandDefinition(
            """
            SELECT actor_id, COUNT(*) AS changes, COUNT(DISTINCT payload->>'s')::int AS files, MAX(seq) AS last_seq
            FROM operations
            WHERE branch_id = @branchId AND seq > @since
            GROUP BY actor_id
            """,
            new { branchId, since }, cancellationToken: ct))).ToList();
        var head = await conn.ExecuteScalarAsync<long?>(new CommandDefinition(
            "SELECT MAX(seq) FROM operations WHERE branch_id = @branchId", new { branchId }, cancellationToken: ct)) ?? 0;
        return new Result(head, rows.OrderBy(r => r.last_seq).Select(r => new Person(r.actor_id, r.changes, r.files, r.last_seq)).ToArray());
    }
}
