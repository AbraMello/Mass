// Copyright Epic Games, Inc. All Rights Reserved.
#pragma once

#include "CoreMinimal.h"

// Compact implementation of the RVO2 / ORCA velocity-obstacle solver.
// Each neighbor contributes a reciprocal half-plane constraint; the linear
// programs select the closest feasible velocity to the navigation preference.
namespace MassHordeRVO2
{
	struct FAgent
	{
		FVector2D Position = FVector2D::ZeroVector;
		FVector2D Velocity = FVector2D::ZeroVector;
		float Height = 0.0f;
		uint32 Id = 0;
		uint32 Group = 1u;
		uint32 Mask = 0xFFFFFFFFu;
	};
	struct FLine
	{
		FVector2D Point = FVector2D::ZeroVector;
		FVector2D Direction = FVector2D::ZeroVector;
	};

	inline float Det(const FVector2D& A, const FVector2D& B) { return A.X * B.Y - A.Y * B.X; }
	inline FVector2D Perp(const FVector2D& V) { return FVector2D(-V.Y, V.X); }

	inline bool LinearProgram1(const TArray<FLine>& Lines, int32 LineNo, float Radius,
		const FVector2D& OptVelocity, bool bDirectionOpt, FVector2D& Result)
	{
		const FLine& Line = Lines[LineNo];
		const float Dot = FVector2D::DotProduct(Line.Point, Line.Direction);
		const float Discriminant = Dot * Dot + Radius * Radius - Line.Point.SizeSquared();
		if (Discriminant < 0.0f) return false;
		const float Root = FMath::Sqrt(Discriminant);
		float Left = -Dot - Root, Right = -Dot + Root;
		for (int32 I = 0; I < LineNo; ++I)
		{
			const float Denominator = Det(Line.Direction, Lines[I].Direction);
			const float Numerator = Det(Lines[I].Direction, Line.Point - Lines[I].Point);
			if (FMath::Abs(Denominator) <= KINDA_SMALL_NUMBER)
			{
				if (Numerator < 0.0f) return false;
				continue;
			}
			const float T = Numerator / Denominator;
			if (Denominator >= 0.0f) Right = FMath::Min(Right, T);
			else Left = FMath::Max(Left, T);
			if (Left > Right) return false;
		}
		if (bDirectionOpt)
			Result = Line.Point + (FVector2D::DotProduct(OptVelocity, Line.Direction) > 0.0f ? Right : Left) * Line.Direction;
		else
			Result = Line.Point + FMath::Clamp(FVector2D::DotProduct(Line.Direction, OptVelocity - Line.Point), Left, Right) * Line.Direction;
		return true;
	}

	inline int32 LinearProgram2(const TArray<FLine>& Lines, float Radius,
		const FVector2D& OptVelocity, bool bDirectionOpt, FVector2D& Result)
	{
		if (bDirectionOpt) Result = OptVelocity * Radius;
		else if (OptVelocity.SizeSquared() > Radius * Radius) Result = OptVelocity.GetSafeNormal() * Radius;
		else Result = OptVelocity;
		for (int32 I = 0; I < Lines.Num(); ++I)
		{
			if (Det(Lines[I].Direction, Lines[I].Point - Result) > 0.0f)
			{
				const FVector2D Previous = Result;
				if (!LinearProgram1(Lines, I, Radius, OptVelocity, bDirectionOpt, Result))
				{
					Result = Previous;
					return I;
				}
			}
		}
		return Lines.Num();
	}

	inline void LinearProgram3(const TArray<FLine>& Lines, int32 BeginLine, float Radius, FVector2D& Result)
	{
		float Distance = 0.0f;
		for (int32 I = BeginLine; I < Lines.Num(); ++I)
		{
			if (Det(Lines[I].Direction, Lines[I].Point - Result) <= Distance) continue;
			TArray<FLine> Projected;
			for (int32 J = 0; J < I; ++J)
			{
				FLine Line;
				const float Denominator = Det(Lines[I].Direction, Lines[J].Direction);
				if (FMath::Abs(Denominator) <= KINDA_SMALL_NUMBER)
				{
					if (FVector2D::DotProduct(Lines[I].Direction, Lines[J].Direction) > 0.0f) continue;
					Line.Point = 0.5f * (Lines[I].Point + Lines[J].Point);
				}
				else
				{
					Line.Point = Lines[I].Point + (Det(Lines[J].Direction, Lines[I].Point - Lines[J].Point) / Denominator) * Lines[I].Direction;
				}
				Line.Direction = (Lines[J].Direction - Lines[I].Direction).GetSafeNormal();
				Projected.Add(Line);
			}
			const FVector2D Previous = Result;
			if (LinearProgram2(Projected, Radius, Perp(Lines[I].Direction), true, Result) < Projected.Num())
				Result = Previous;
			Distance = Det(Lines[I].Direction, Lines[I].Point - Result);
		}
	}

	inline FVector2D Solve(const FVector2D& Position, const FVector2D& Velocity,
		const FVector2D& Preferred, const TArray<FAgent>& Neighbors,
		float Radius, float MaxSpeed, float TimeHorizon, float TimeStep, uint32 OwnAgentId)
	{
		TArray<FLine> Lines;
		Lines.Reserve(Neighbors.Num());
		const float InvHorizon = 1.0f / FMath::Max(TimeHorizon, 0.01f);
		const float InvStep = 1.0f / FMath::Max(TimeStep, 0.001f);
		const float CombinedRadius = Radius * 2.0f;
		const float CombinedRadiusSq = CombinedRadius * CombinedRadius;
		for (const FAgent& Other : Neighbors)
		{
			FVector2D RelativePosition = Other.Position - Position;
			const FVector2D RelativeVelocity = Velocity - Other.Velocity;
			float DistanceSq = RelativePosition.SizeSquared();

			// Coincident agents must still repel one another. Skipping a zero
			// separation vector leaves perfectly overlapping agents with no ORCA
			// constraint, so derive a stable, opposite direction from their IDs.
			if (DistanceSq <= KINDA_SMALL_NUMBER)
			{
				const uint32 LowId = FMath::Min(OwnAgentId, Other.Id);
				const uint32 HighId = FMath::Max(OwnAgentId, Other.Id);
				const uint32 PairHash = (LowId * 73856093u) ^ (HighId * 19349663u);
				const float Angle = static_cast<float>(PairHash % 62832u) * 0.0001f;
				FVector2D SeparationDirection(FMath::Cos(Angle), FMath::Sin(Angle));
				if (OwnAgentId > Other.Id)
				{
					SeparationDirection *= -1.0f;
				}
				RelativePosition = SeparationDirection; // 1 cm virtual separation
				DistanceSq = RelativePosition.SizeSquared();
			}
			FLine Line;
			FVector2D U;
			if (DistanceSq > CombinedRadiusSq)
			{
				const FVector2D W = RelativeVelocity - InvHorizon * RelativePosition;
				const float WLengthSq = W.SizeSquared();
				const float Dot = FVector2D::DotProduct(W, RelativePosition);
				if (Dot < 0.0f && Dot * Dot > CombinedRadiusSq * WLengthSq)
				{
					const float WLength = FMath::Sqrt(WLengthSq);
					const FVector2D UnitW = WLength > KINDA_SMALL_NUMBER ? W / WLength : FVector2D::ZeroVector;
					Line.Direction = Perp(UnitW);
					U = (CombinedRadius * InvHorizon - WLength) * UnitW;
				}
				else
				{
					const float Leg = FMath::Sqrt(FMath::Max(0.0f, DistanceSq - CombinedRadiusSq));
					if (Det(RelativePosition, W) > 0.0f)
						Line.Direction = (RelativePosition * Leg + Perp(RelativePosition) * CombinedRadius) / DistanceSq;
					else
						Line.Direction = -(RelativePosition * Leg - Perp(RelativePosition) * CombinedRadius) / DistanceSq;
					U = FVector2D::DotProduct(RelativeVelocity, Line.Direction) * Line.Direction - RelativeVelocity;
				}
			}
			else
			{
				const FVector2D W = RelativeVelocity - InvStep * RelativePosition;
				const float WLength = W.Size();
				const FVector2D UnitW = WLength > KINDA_SMALL_NUMBER ? W / WLength : FVector2D::ZeroVector;
				Line.Direction = Perp(UnitW);
				U = (CombinedRadius * InvStep - WLength) * UnitW;
			}
			Line.Point = Velocity + 0.5f * U;
			Lines.Add(Line);
		}
		FVector2D Result = FVector2D::ZeroVector;
		const int32 Failed = LinearProgram2(Lines, MaxSpeed, Preferred, false, Result);
		if (Failed < Lines.Num()) LinearProgram3(Lines, Failed, MaxSpeed, Result);
		return Result;
	}
}
